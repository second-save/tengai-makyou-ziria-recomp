// Plugs the recompiled game code into XeniOS: game functions run as compiled
// C++, everything else (kernel imports, kernel trampolines) stays with Xenia.
// Design notes: NOTES.md, "Runtime on XeniOS".
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifdef __linux__
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#endif
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "xenia/base/clock.h"
#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"
#include "xenia/base/mapped_memory.h"
#include "xenia/cpu/backend/backend.h"
#include "xenia/cpu/function.h"
#include "xenia/cpu/processor.h"
#include "xenia/cpu/thread_state.h"
#include "xenia/emulator.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/ui/imgui_drawer.h"
#include "xenia/ui/window.h"
#include "xenia/ui/windowed_app_context.h"
#include "xenia/memory.h"
#include "xenia/vfs/devices/disc_image_device.h"
#include "xenia/vfs/virtual_file_system.h"

#include "ppc_recomp_shared.h"
#include "xenia_overrides.h"

using XCtx = xe::cpu::ppc::PPCContext;

#include "xenia/base/cvar.h"
DECLARE_int32(log_level);
DECLARE_bool(log_high_frequency_kernel_calls);

namespace xe::cpu {
// Added to cpu/xex_module.cc by recomp/patches/xenios.patch.
extern std::unique_ptr<GuestFunction> (*precompiled_function_factory)(
    Module* module, uint32_t address);
}  // namespace xe::cpu

void** RecompFuncTable;
// ZIRIA_JIT_RANGE=lo:hi (hex) leaves that address range to Xenia's JIT. The
// recompiled code only honours it when built with -DZIRIA_BISECT=ON.
uint32_t RecompJitLo, RecompJitSpan;
// Generated next to the import stubs, zero-terminated.
extern const uint32_t RecompImportThunks[];

namespace {

// xenia_overrides.h finds `preempt` at sizeof(PPCContext) from the context.
struct RecompFrame {
  PPCContext ctx;
  const volatile uint8_t* preempt;
  XCtx* x;
};
static_assert(offsetof(RecompFrame, preempt) == sizeof(PPCContext));

#define REGS(X)                                                              \
  X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13)  \
  X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23) X(24) X(25)    \
  X(26) X(27) X(28) X(29) X(30) X(31)

// CR, XER and FPSCR do not carry meaning across a call, so they stay behind.
void ToRecomp(const XCtx* x, PPCContext& c) {
#define X(n) c.r##n.u64 = x->r[n]; c.f##n.f64 = x->f[n];
  REGS(X)
#undef X
  c.lr = x->lr;
  c.ctr.u64 = x->ctr;
}

void ToXenia(const PPCContext& c, XCtx* x) {
#define X(n) x->r[n] = c.r##n.u64; x->f[n] = c.f##n.f64;
  REGS(X)
#undef X
  x->lr = c.lr;
  x->ctr = c.ctr.u64;
}

// XenonRecomp keeps a vector fully byte-reversed, Xenia keeps its words in order.
// shortcut: only v0-v31 cross the boundary, add v32-v127 if a callback needs them.
void VectorsToRecomp(const XCtx* x, PPCContext& c) {
#define X(n) for (int i = 0; i < 4; i++) c.v##n.u32[3 - i] = x->v[n].u32[i];
  REGS(X)
#undef X
}

void VectorsToXenia(const PPCContext& c, XCtx* x) {
#define X(n) for (int i = 0; i < 4; i++) x->v[n].u32[i] = c.v##n.u32[3 - i];
  REGS(X)
#undef X
}

class RecompFunction : public xe::cpu::GuestFunction {
 public:
  RecompFunction(xe::cpu::Module* module, uint32_t address, PPCFunc* host)
      : GuestFunction(module, address), host_(host) {}

  // Non-null tells Processor::DemandFunction there is nothing to compile.
  uint8_t* machine_code() const override {
    return reinterpret_cast<uint8_t*>(host_);
  }
  size_t machine_code_length() const override { return 0; }

 protected:
  bool CallImpl(xe::cpu::ThreadState* thread_state,
                uint32_t return_address) override {
    XCtx* x = thread_state->context();
    RecompFrame frame;
    frame.preempt = &x->preempt_requested;
    frame.x = x;
    ToRecomp(x, frame.ctx);
    VectorsToRecomp(x, frame.ctx);
    frame.ctx.lr = return_address;
    // The generated code changes rounding and flush-to-zero as it goes.
    const uint32_t host_fpcr = frame.ctx.fpscr.getcsr();
    frame.ctx.fpscr.loadFromHost();
    host_(frame.ctx, x->virtual_membase);
    frame.ctx.fpscr.setcsr(host_fpcr);
    ToXenia(frame.ctx, x);
    VectorsToXenia(frame.ctx, x);
    return true;
  }

 private:
  PPCFunc* host_;
};

std::unordered_set<uint32_t>* import_thunks;

std::unique_ptr<xe::cpu::GuestFunction> CreateRecompFunction(
    xe::cpu::Module* module, uint32_t address) {
  const uint64_t offset = uint64_t(address) - PPC_CODE_BASE;
  if (offset >= PPC_CODE_SIZE || !RecompFuncTable[offset >> 2] ||
      import_thunks->count(address) || address - RecompJitLo < RecompJitSpan) {
    return nullptr;  // Xenia's JIT takes it (import thunks stay externs).
  }
  return std::make_unique<RecompFunction>(
      module, address, reinterpret_cast<PPCFunc*>(RecompFuncTable[offset >> 2]));
}

#ifdef __linux__
// `kill -USR1 <pid>`: every thread writes "sample <tid> <pc> <frames...>" to
// stderr as offsets into the executable, for hangs where no debugger runs.
// Symbolize with the unstripped build: llvm-symbolizer -e xenia_edge 0xOFF.
void SampleThread(int, siginfo_t*, void* uc) {
  Dl_info d;
  dladdr(reinterpret_cast<void*>(&SampleThread), &d);
  const auto base = reinterpret_cast<uintptr_t>(d.dli_fbase);
  void* pcs[32];
  const int n = backtrace(pcs, 32);
  char buf[640];
  int len = snprintf(buf, sizeof(buf), "sample %ld %lx", long(syscall(SYS_gettid)),
                     static_cast<ucontext_t*>(uc)->uc_mcontext.gregs[REG_RIP] - base);
  for (int i = 2; i < n && len < int(sizeof(buf)) - 20; i++) {  // 0-1: handler, trampoline
    len += snprintf(buf + len, sizeof(buf) - len, " %lx", reinterpret_cast<uintptr_t>(pcs[i]) - base);
  }
  buf[len++] = '\n';
  write(2, buf, len);
}
void SampleAll(int, siginfo_t*, void*) {
  // Debug: full kernel call logging while the file /tmp/ziria_klog exists.
  const bool klog = access("/tmp/ziria_klog", F_OK) == 0;
  cvars::log_level = klog ? 3 : 2;
  cvars::log_high_frequency_kernel_calls = klog;
  if (DIR* dir = opendir("/proc/self/task")) {
    while (dirent* e = readdir(dir)) {
      if (e->d_name[0] != '.') syscall(SYS_tgkill, getpid(), atoi(e->d_name), SIGUSR2);
    }
    closedir(dir);
  }
}
#endif

struct Init {
  Init() {
#ifdef __linux__
    struct sigaction sa = {};
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sa.sa_sigaction = SampleAll;
    sigaction(SIGUSR1, &sa, nullptr);
    sa.sa_sigaction = SampleThread;
    sigaction(SIGUSR2, &sa, nullptr);
#endif
    RecompFuncTable =
        static_cast<void**>(calloc(PPC_CODE_SIZE / 4 + 1, sizeof(void*)));
    for (auto* m = PPCFuncMappings; m->host; m++) {
      RecompFuncTable[(m->guest - PPC_CODE_BASE) >> 2] =
          reinterpret_cast<void*>(m->host);
    }
    import_thunks = new std::unordered_set<uint32_t>();
    for (auto* t = RecompImportThunks; *t; t++) {
      import_thunks->insert(*t);
    }
    // Xenia's crash log gives raw host PCs: subtract this, then `atos`.
#ifdef __APPLE__
    fprintf(stderr, "recomp: image slide 0x%lx\n",
            long(_dyld_get_image_vmaddr_slide(0)));
#endif
    if (const char* range = getenv("ZIRIA_JIT_RANGE")) {
      char* end;
      RecompJitLo = strtoul(range, &end, 16);
      RecompJitSpan = strtoul(end + 1, nullptr, 16) - RecompJitLo;
    }
    // ZIRIA_JIT=1 runs the game on Xenia's JIT instead, for comparison.
    if (!getenv("ZIRIA_JIT")) {
      xe::cpu::precompiled_function_factory = &CreateRecompFunction;
    }
  }
} init;

}  // namespace

extern "C" uint64_t RecompTimebase() {
  return xe::Clock::QueryGuestTickCount();
}

extern "C" void RecompPreempt(PPCContext& ctx) {
  XCtx* x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  x->preempt_requested = 0;  // The handler raises it again to retry later.
  if (auto handler = xe::cpu::backend::preempt_yield_handler) {
    handler(x);
  }
}

extern "C" void RecompCallXenia(PPCContext& ctx, uint32_t address,
                                void** cache) {
  XCtx* x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  auto* function =
      cache ? static_cast<xe::cpu::Function*>(*cache) : nullptr;
  if (!function) {
    function = x->processor->ResolveFunction(address);
    if (!function) {
      fprintf(stderr, "recomp: call to %08X (lr %08X) is not code\n", address,
              uint32_t(ctx.lr));
      abort();
    }
    if (cache) {
      *cache = function;
    }
    if (!cache && !import_thunks->count(address)) {
      // Code the recompiler did not see as a function (missed jump table?).
      fprintf(stderr, "recomp: %08X runs on the JIT (called from %08X)\n",
              address, uint32_t(ctx.lr));
    }
  }
  ToXenia(ctx, x);
  if (function->behavior() == xe::cpu::Function::Behavior::kExtern) {
    auto* guest = static_cast<xe::cpu::GuestFunction*>(function);
    if (auto handler = guest->extern_handler()) {
      handler(x, x->kernel_state);
    } else {
      XELOGE("recomp: unimplemented import {} called from {:08X}",
             function->name(), uint32_t(ctx.lr));
    }
  } else {
    function->Call(x->thread_state, uint32_t(ctx.lr));
  }
  ToRecomp(x, ctx);
}

namespace xe::kernel {
KernelState* kernel_state();  // kernel_state.cc
}  // namespace xe::kernel

// Movie subtitles: game:\ziria_subs.tsv, built by tools/movie_subs.py from
// text/movies.tsv. One cue per line: movie name (movie_001, RED_CI as in the
// game's movie table), start s, end s, text ("\n"
// written as a backslash-n). The player below blocks until the movie ends, so
// a host thread shows each cue on the emulator's ImGui overlay meanwhile.
namespace {

struct Cue {
  double start, end;
  std::string text;
};

// A translation file: from the app (macOS: Contents/Resources, else next to
// the executable), or else from the game folder (game:\NAME).
std::unique_ptr<xe::MappedMemory> OpenPatchFile(const char* name) {
  const auto exe = xe::filesystem::GetExecutableFolder();
  for (const auto& path : {exe / ".." / "Resources" / name, exe / name}) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
      if (auto map = xe::MappedMemory::Open(path, xe::MappedMemory::Mode::kRead)) {
        return map;
      }
    }
  }
  auto* ks = xe::kernel::kernel_state();
  auto* entry = ks ? ks->file_system()->ResolvePath(std::string("game:\\") + name)
                   : nullptr;
  return entry ? entry->OpenMapped(xe::MappedMemory::Mode::kRead) : nullptr;
}

const std::map<std::string, std::vector<Cue>>& MovieCues() {
  static const auto cues = [] {
    std::map<std::string, std::vector<Cue>> cues;
    auto map = OpenPatchFile("ziria_subs.tsv");
    if (!map) return cues;
    std::istringstream in(
        std::string(reinterpret_cast<const char*>(map->data()), map->size()));
    std::string line;
    while (std::getline(in, line)) {
      std::istringstream f(line);
      std::string name, start, end, text;
      if (!std::getline(f, name, '\t') || !std::getline(f, start, '\t') ||
          !std::getline(f, end, '\t') || !std::getline(f, text)) {
        continue;
      }
      for (size_t i; (i = text.find("\\n")) != std::string::npos;) {
        text.replace(i, 2, "\n");
      }
      cues[name].push_back({atof(start.c_str()), atof(end.c_str()), text});
    }
    fprintf(stderr, "recomp: ziria_subs.tsv: %zu movies\n", cues.size());
    return cues;
  }();
  return cues;
}

void ShowSubtitle(std::string text) {
  auto* emulator = xe::kernel::kernel_state()->emulator();
  auto* drawer = emulator->imgui_drawer();
  if (!drawer || !emulator->display_window()) return;
  emulator->display_window()->app_context().CallInUIThread(
      [drawer, text = std::move(text)] { drawer->SetSubtitle(text); });
}

class SubtitleTrack {
 public:
  explicit SubtitleTrack(const std::vector<Cue>* cues) {
    if (cues) thread_ = std::thread([this, cues] { Run(*cues); });
  }
  ~SubtitleTrack() {
    if (!thread_.joinable()) return;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
    ShowSubtitle({});
  }

 private:
  void Run(const std::vector<Cue>& cues) {
    const auto t0 = std::chrono::steady_clock::now();
    auto at = [t0](double s) {
      return t0 + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                      std::chrono::duration<double>(s));
    };
    std::unique_lock<std::mutex> lock(mutex_);
    for (const Cue& cue : cues) {
      if (wake_.wait_until(lock, at(cue.start), [this] { return stop_; })) return;
      ShowSubtitle(cue.text);
      if (wake_.wait_until(lock, at(cue.end), [this] { return stop_; })) return;
      ShowSubtitle({});
    }
  }

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable wake_;
  bool stop_ = false;
};

}  // namespace

// Movie player (index, skip button mask, pad source, name). The story movies
// pass no skip mask; give them START so a long cutscene can be skipped.
PPC_FUNC_IMPL(__imp__sub_821687F8);
PPC_FUNC(sub_821687F8) {
  if (!ctx.r4.u32) {
    ctx.r4.u64 = 0x0010;  // XINPUT_GAMEPAD_START
  }
  // QA: ZIRIA_MOVIE=N plays movie N in place of the first boot logo.
  static const char* test_movie = getenv("ZIRIA_MOVIE");
  if (test_movie && ctx.r3.u32 == 18) {
    ctx.r3.u64 = uint32_t(atoi(test_movie));
    test_movie = nullptr;
  }
  // The movie table: 28-byte entries, +4 the file's base name (movie_001).
  std::string name;
  if (ctx.r3.u32 <= 20) {
    name = reinterpret_cast<const char*>(
        base + PPC_LOAD_U32(0x826CECD8 + 28 * ctx.r3.u32));
  }
  fprintf(stderr, "recomp: movie %u %s\n", ctx.r3.u32, name.c_str());
  const auto& cues = MovieCues();
  const auto it = cues.find(name);
  SubtitleTrack track(it == cues.end() ? nullptr : &it->second);
  __imp__sub_821687F8(ctx, base);
}

// Translated text. tools/script_text.py builds game:\ziria_en.bin, a table of
// (FNV-1a 64 of the original message, translation). The table is copied into
// guest memory once; the expander below then reads translations from there.
namespace {

// Same rules as measure() in tools/script_text.py; keep the two in step.
int ArgBytes(uint8_t c, uint8_t s) {
  switch (c << 8 | s) {
    case 0x0100: case 0x0101: case 0x0102: case 0x0103: case 0x0110:
    case 0x0120: return 0;
    case 0x0200: case 0x0201: case 0x0202: case 0x0203: case 0x0204:
    case 0x0221: case 0x0222:
    case 0x0223: case 0x0235: case 0x0236: return 2;
    case 0x0501: case 0x0503: case 0x0504: case 0x0505: case 0x0510: return 4;
    case 0x0600: case 0x0630: return 2;
    case 0x070b: case 0x0710: return 2;
    case 0x070c: return 4;
    case 0x0848: case 0x0850: case 0x0860: case 0x0870: return 2;
    case 0x0863: case 0x0864: return 6;
    case 0x0865: case 0x0866: return 8;
  }
  return (c == 0x02 || c == 0x03 || c == 0x04 || c == 0x07 || c == 0x08) ? 0
                                                                       : -1;
}

// Bytes of the message at p before its terminator (a 00 where a token
// starts; strings in the executable often have no second 00); 0 if it isn't
// one.
uint32_t MeasureMessage(const uint8_t* p, uint32_t limit) {
  uint32_t i = 0;
  while (i + 1 < limit) {
    const uint8_t c = p[i], s = p[i + 1];
    if (c == 0) {
      return i;
    }
    if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc)) {
      i += 2;
    } else if ((c >= 0x20 && c < 0x7f) || (c >= 0xa1 && c <= 0xdf)) {
      i += 1;
    } else {
      const int a = ArgBytes(c, s);
      if (a < 0) {
        return 0;
      }
      i += 2 + a;
    }
  }
  return 0;
}

// A message's key: FNV-1a 64 of its n bytes and a 00 00 terminator, as
// fnv64(encode(text)) in tools/script_text.py.
uint64_t Fnv64(const uint8_t* p, uint32_t n) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (uint32_t i = 0; i < n + 2; i++) {
    h = ((i < n ? p[i] : 0) ^ h) * 0x100000001b3ull;
  }
  return h;
}

// key -> guest address of the translation.
using TextTable = std::unordered_map<uint64_t, uint32_t>;

// The speaker's name on the plate: the text the dialogue box lays on its row 3
// (sub_821A9364 lays the name there, whoever speaks: the expander only sees
// some of them, never Ziria's).
std::string plate_name;
// The plate x positions SpacePlate last wrote: a plate already spaced is left
// alone (narrow glyphs stay evenly spaced, so "???" kept being squeezed).
std::vector<float> plate_spaced;

// Translations the load redirected table slots to -> the Japanese they
// replaced (the layout then only sees the English).
std::unordered_map<uint32_t, uint32_t> japanese_of;

TextTable* LoadTextTable(XCtx* x) {
  auto* table = new TextTable();
  auto map = OpenPatchFile("ziria_en.bin");
  if (!map) return table;
  const uint8_t* d = map ? map->data() : nullptr;
  uint32_t count = 0;
  if (!d || map->size() < 8 || memcmp(d, "ZEN1", 4) ||
      (memcpy(&count, d + 4, 4), 8 + uint64_t(count) * 16 > map->size())) {
    fprintf(stderr, "recomp: ziria_en.bin: not a text table, ignored\n");
    return table;
  }
  const uint8_t* blob = d + 8 + count * 16;
  const uint32_t blob_size = uint32_t(map->size() - (blob - d));
  const uint32_t guest = x->kernel_state->memory()->SystemHeapAlloc(blob_size);
  memcpy(x->kernel_state->memory()->TranslateVirtual<uint8_t*>(guest), blob,
         blob_size);
  for (uint32_t i = 0; i < count; i++) {
    uint64_t key;
    uint32_t offset;
    memcpy(&key, d + 8 + i * 16, 8);
    memcpy(&offset, d + 16 + i * 16, 4);
    (*table)[key] = guest + offset;
  }
  fprintf(stderr, "recomp: ziria_en.bin: %u messages\n", count);
  // Tables in .data (items, skills, places...) point at their strings in
  // .rdata; code that composes text from them (an item name in a message,
  // "Weapon: <name>") never passes the string through a hook. Point every
  // such slot at the translation instead.
  uint8_t* const mem = x->virtual_membase;
  uint32_t slots = 0;
  auto slot = [&](uint32_t a) {
    uint32_t v;
    memcpy(&v, mem + a, 4);
    return __builtin_bswap32(v);
  };
  // A hiragana string, maybe after ASCII digits (3きんす, 94じらいあ): a
  // furigana dictionary reading.
  auto furigana = [&](uint32_t v) {
    if (v - 0x82000400 >= 0x12e9d4) return false;
    const uint8_t* p = mem + v;
    while (*p >= '0' && *p <= '9') p++;
    int n = 0;
    for (; p[0] == 0x82 && p[1] >= 0x9f && p[1] <= 0xf1; p += 2) n++;
    return n > 0 && p[0] == 0;
  };
  for (uint32_t a = 0x826c0000; a < 0x826c0000 + 0x844178; a += 4) {
    const uint32_t v = slot(a);
    if (v - 0x82000400 >= 0x12e9d4) continue;
    // The furigana dictionary pairs a word with its reading; a translated
    // word there would put Japanese ruby over the English text.
    if (furigana(slot(a - 4)) || furigana(slot(a + 4))) continue;
    const uint32_t n = MeasureMessage(mem + v, 4096);
    if (!n) continue;
    auto it = table->find(Fnv64(mem + v, n));
    if (it == table->end()) continue;
    japanese_of.emplace(it->second, v);
    const uint32_t t = __builtin_bswap32(it->second);
    memcpy(mem + a, &t, 4);
    slots++;
  }
  fprintf(stderr, "recomp: ziria_en.bin: %u table pointers redirected\n",
          slots);
  return table;
}

// The translation of the message at guest address a, or 0. ZIRIA_TEXT_LOG=1
// prints each message's key (to find a line seen on screen) and whether it
// has one; misses only if log_miss (the layout sees every tail of a message).
TextTable* Table(XCtx* x) {
  static TextTable* table = LoadTextTable(x);
  return table;
}

uint32_t Translate(XCtx* x, uint32_t a, bool log_miss = true) {
  TextTable* const table = Table(x);
  static const bool log = getenv("ZIRIA_TEXT_LOG");
  if (table->empty() && !log) return 0;
  const uint8_t* p = x->virtual_membase + a;
  const uint32_t n = MeasureMessage(p, 4096);
  if (!n) return 0;
  const uint64_t key = Fnv64(p, n);
  auto it = table->find(key);
  if (log && (log_miss || it != table->end())) {
    fprintf(stderr, "recomp: text %016llx %s\n", (unsigned long long)key,
            it == table->end() ? "-" : "translated");
  }
  return it == table->end() ? 0 : it->second;
}

bool IsEnglish(const uint8_t* p);

// Text the game composed from table strings (an item's description title is
// {0220}reading{0220}name, ruby over the name): if any plain run in it has a
// translation, a copy with the runs translated and their ruby dropped, in one
// of a few scratch buffers; else 0.
uint32_t TranslateRuns(XCtx* x, uint32_t a) {
  TextTable* const table = Table(x);
  if (table->empty()) return 0;
  const uint8_t* const p = x->virtual_membase + a;
  const uint32_t n = MeasureMessage(p, 4096);
  if (!n) return 0;
  auto is_code = [&](uint32_t i) {
    const uint8_t c = p[i];
    return c < 0x20 || c == 0x7f;
  };
  auto code_len = [&](uint32_t i) {
    const int a = ArgBytes(p[i], p[i + 1]);
    return uint32_t(2 + (a > 0 ? a : 0));
  };
  std::string out;
  bool changed = false;
  uint32_t i = 0;
  while (i < n) {
    uint32_t ruby = i;  // where a {0220}reading{0220} before the run starts
    bool has_ruby = false;
    if (p[i] == 0x02 && p[i + 1] == 0x20) {
      uint32_t j = i + 2;
      while (j < n && !(p[j] == 0x02 && p[j + 1] == 0x20)) {
        j += is_code(j) ? code_len(j) : ((p[j] >= 0x81 && p[j] <= 0x9f) ||
                                         p[j] >= 0xe0) ? 2 : 1;
      }
      if (j < n) {
        has_ruby = true;
        i = j + 2;
      }
    }
    if (i < n && is_code(i)) {
      out.append(reinterpret_cast<const char*>(p + ruby), i - ruby);
      out.append(reinterpret_cast<const char*>(p + i), code_len(i));
      i += code_len(i);
      continue;
    }
    uint32_t k = i;
    while (k < n && !is_code(k)) {
      k += ((p[k] >= 0x81 && p[k] <= 0x9f) || p[k] >= 0xe0) ? 2 : 1;
    }
    auto it = k > i ? table->find(Fnv64(p + i, k - i)) : table->end();
    // A name already in English (a table pointer redirected): drop its ruby.
    const uint8_t* q = p + i;
    if (has_ruby && it == table->end() && IsEnglish(q)) {
      out.append(reinterpret_cast<const char*>(p + i), k - i);
      changed = true;
    } else if (it != table->end()) {
      const uint8_t* t = x->virtual_membase + it->second;
      out.append(reinterpret_cast<const char*>(t), MeasureMessage(t, 4096));
      changed = true;
    } else {
      out.append(reinterpret_cast<const char*>(p + ruby), k - ruby);
    }
    i = k;
  }
  if (!changed) return 0;
  constexpr uint32_t kSlots = 8, kSlot = 1024;
  static uint32_t scratch = 0, next = 0;
  if (!scratch) {
    scratch = x->kernel_state->memory()->SystemHeapAlloc(kSlots * kSlot);
  }
  if (out.size() + 2 > kSlot) return 0;
  const uint32_t dst = scratch + (next++ % kSlots) * kSlot;
  uint8_t* const d = x->virtual_membase + dst;
  memcpy(d, out.data(), out.size());
  d[out.size()] = d[out.size() + 1] = 0;
  return dst;
}

// TranslateRuns into a buffer that is never reused: the typing routine reads a
// slot's string over many frames, one letter a call.
uint32_t StableRuns(XCtx* x, uint32_t a) {
  const uint32_t r = TranslateRuns(x, a);
  if (!r) return 0;
  static std::unordered_map<uint64_t, uint32_t> kept;
  const uint8_t* p = x->virtual_membase + r;
  const uint32_t n = MeasureMessage(p, 1024);
  auto [it, fresh] = kept.emplace(Fnv64(p, n), 0);
  if (fresh) {
    it->second = x->kernel_state->memory()->SystemHeapAlloc(n + 2);
    memcpy(x->virtual_membase + it->second, p, n);
    memset(x->virtual_membase + it->second + n, 0, 2);
  }
  return it->second;
}

// An item name in a message ({0235}/{0236}) expands to {0220}reading{0220}name,
// the reading drawn as ruby over the name. The name is English (its table slot
// is redirected) and the ruby left it blank ("received “”!"): drop the
// reading when an English letter or digit follows it.
void DropEnglishRuby(uint8_t* p) {
  uint32_t len = MeasureMessage(p, 5120);
  auto step = [&](uint32_t i) -> uint32_t {
    const uint8_t c = p[i];
    if (c < 0x20 || c == 0x7f) return 2 + std::max(0, ArgBytes(c, p[i + 1]));
    return ((c >= 0x81 && c <= 0x9f) || c >= 0xe0) ? 2 : 1;
  };
  for (uint32_t i = 0; i + 1 < len;) {
    if (!(p[i] == 0x02 && p[i + 1] == 0x20)) {
      i += step(i);
      continue;
    }
    uint32_t j = i + 2;
    while (j + 1 < len && !(p[j] == 0x02 && p[j + 1] == 0x20)) j += step(j);
    const uint32_t name = j + 2;
    if (name + 1 >= len || p[name] != 0x82 || p[name + 1] < 0x4f ||
        p[name + 1] > 0x9a) {
      i = name;
      continue;
    }
    memmove(p + i, p + name, len + 2 - name);  // with the 00 00 after
    len -= name - i;
  }
}

}  // namespace

// The text expander (message, buffer, ...): copies a message into its
// buffer, expanding names and numbers. Every message the scripts show passes
// through it, so a translation goes in by changing the message pointer.
// sub_821A85D8(p): is p event-script text (inside the loaded script or the
// expander's output)? The expander reads {0235 id} as a key item (table
// 0x826E8208) only then: a translation lives in ziria_en.bin, so the letter
// in "Ziria received ..." came out blank. The range of the translation of a
// script message being expanded counts as script.
uint32_t script_en_lo = 0, script_en_hi = 0;

PPC_FUNC_IMPL(__imp__sub_821A85D8);
PPC_FUNC(sub_821A85D8) {
  if (ctx.r3.u32 - script_en_lo < script_en_hi - script_en_lo) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_821A85D8(ctx, base);
}

PPC_FUNC_IMPL(__imp__sub_822BFF88);
PPC_FUNC(sub_822BFF88) {
  script_en_lo = script_en_hi = 0;
  if (uint32_t t = Translate(reinterpret_cast<RecompFrame*>(&ctx)->x,
                             ctx.r3.u32)) {
    PPCContext probe = ctx;
    __imp__sub_821A85D8(probe, base);  // the Japanese original's answer
    if (probe.r3.u32 & 0xff) {
      script_en_lo = t;
      script_en_hi = t + MeasureMessage(base + t, 8192) + 2;
    }
    ctx.r3.u64 = t;
  }
  __imp__sub_822BFF88(ctx, base);
  script_en_lo = script_en_hi = 0;
  DropEnglishRuby(base + ctx.r3.u32);
  // A character's name expands to {0220}reading{0220}name with the name still
  // Japanese (the name table sits in the furigana dictionary, not redirected):
  // put the English in. It is shorter than what it replaces.
  if (uint32_t r = TranslateRuns(reinterpret_cast<RecompFrame*>(&ctx)->x,
                                 ctx.r3.u32)) {
    const uint32_t n = MeasureMessage(base + r, 5120);
    if (n <= MeasureMessage(base + ctx.r3.u32, 5120)) {
      memcpy(base + ctx.r3.u32, base + r, n + 2);
    }
  }
  // ZIRIA_EXPAND_LOG=1: the expander's output (debug).
  static const bool log = getenv("ZIRIA_EXPAND_LOG");
  if (log) {
    const uint8_t* p = base + ctx.r3.u32;
    std::string hex;
    char b[3];
    for (uint32_t i = 0, n = MeasureMessage(p, 5120); i < n; i++) {
      snprintf(b, 3, "%02x", p[i]);
      hex += b;
    }
    fprintf(stderr, "recomp: expanded %s\n", hex.c_str());
  }
}

// Proportional spacing in the dialogue box. The box lays text out on a grid
// of 36 px cells (window +276 columns, +280 rows, +284 records of 52 bytes;
// record +0/+4 = column/row as floats, or pixels when +48 == 2 as on the
// name plate). English is written with the font's full-width letters, whose
// ink sits inside the cell; moving each record so the ink follows a pen gives
// proportional text. Widths come from text/glyph_ink.tsv
// (tools/measure_glyphs.py); keep the two in step.
namespace {

constexpr float kCell = 36;
constexpr float kGap = 3;     // between ink of neighbouring letters
constexpr float kSpace = 11;  // full-width space in English text
constexpr int kDialogueCols = 22, kDialogueRows = 4, kWideCols = 64;
// Letters (vertical text) laid horizontally. A record's x is drawn at
// x * 72 px + the window's x origin (+4), y at about 38 px a unit (15 units
// fit the page). A line holds 40 cells (the grid's columns); en.tsv keeps
// letter lines to 40 characters and to the Japanese line breaks
// (tools/script_text.py check).
constexpr float kLetterUnitX = 72, kLetterMargin = 108;  // px from the left
constexpr float kLetterLine = 1.15f, kLetterHeight = 15;


struct Ink {
  uint16_t code;
  uint8_t left, right;
};
constexpr Ink kInk[] = {
    {0x8260, 6, 29}, {0x8261, 8, 27}, {0x8262, 8, 27}, {0x8263, 7, 28},
    {0x8264, 8, 27}, {0x8265, 8, 27}, {0x8266, 7, 28}, {0x8267, 5, 29},
    {0x8268, 13, 22}, {0x8269, 11, 24}, {0x826a, 6, 29}, {0x826b, 8, 27},
    {0x826c, 3, 32}, {0x826d, 6, 29}, {0x826e, 7, 28}, {0x826f, 8, 27},
    {0x8270, 7, 28}, {0x8271, 6, 29}, {0x8272, 9, 26}, {0x8273, 6, 29},
    {0x8274, 6, 29}, {0x8275, 6, 29}, {0x8276, 2, 33}, {0x8277, 6, 29},
    {0x8278, 6, 29}, {0x8279, 8, 27}, {0x8281, 10, 25}, {0x8282, 8, 27},
    {0x8283, 11, 24}, {0x8284, 9, 26}, {0x8285, 11, 24}, {0x8286, 12, 23},
    {0x8287, 9, 26}, {0x8288, 8, 27}, {0x8289, 14, 22}, {0x828a, 14, 22},
    {0x828b, 8, 27}, {0x828c, 14, 21}, {0x828d, 4, 31}, {0x828e, 9, 26},
    {0x828f, 10, 25}, {0x8290, 9, 26}, {0x8291, 8, 26}, {0x8292, 11, 24},
    {0x8293, 12, 24}, {0x8294, 12, 23}, {0x8295, 9, 26}, {0x8296, 8, 27},
    {0x8297, 4, 31}, {0x8298, 8, 27}, {0x8299, 9, 26}, {0x829a, 11, 24},
    {0x824f, 9, 26}, {0x8250, 10, 24}, {0x8251, 9, 26}, {0x8252, 9, 26},
    {0x8253, 8, 26}, {0x8254, 9, 26}, {0x8255, 9, 26}, {0x8256, 9, 26},
    {0x8257, 9, 26}, {0x8258, 9, 26}, {0x8149, 15, 20}, {0x8148, 9, 26},
    {0x8169, 23, 33}, {0x816a, 2, 12}, {0x8143, 2, 7}, {0x817c, 6, 29},
    {0x8144, 2, 7}, {0x8146, 15, 20}, {0x8147, 15, 20}, {0x8195, 5, 29},
    {0x815e, 3, 33}, {0x8193, 4, 31}, {0x817b, 6, 29}, {0x8181, 6, 29},
    {0x8196, 8, 27}, {0x816d, 25, 33}, {0x816e, 2, 10}, {0x8183, 7, 28},
    {0x8184, 7, 28}, {0x8190, 10, 25}, {0x8197, 3, 31}, {0x8160, 3, 32},
    {0x8167, 22, 34}, {0x8168, 1, 12}, {0x8165, 29, 34}, {0x8166, 1, 6},
    {0x814d, 13, 22}, {0x815d, 13, 22}, {0x8194, 8, 27},
};

const Ink* FindInk(uint16_t code) {
  for (const Ink& i : kInk) {
    if (i.code == code) return &i;
  }
  return nullptr;
}

float LoadF(uint8_t* base, uint32_t a) {
  const uint32_t u = PPC_LOAD_U32(a);
  float f;
  memcpy(&f, &u, 4);
  return f;
}

// The letter's script (sub_821BF400; pointer at 0x82B837B0, 8-byte entries:
// value, float): a voice id (>= 0) or -1 fades in the next line, -2 skips a
// line (a Japanese blank line), -3 turns the page and sets the window's x
// origin to the float, -4 ends. Per line: its page's x origin and the line's
// place on its page, and the page's line count. False if no end was found.
struct LetterLine {
  float origin;
  int index, count;
};
bool LetterPages(uint8_t* base, uint32_t w, std::vector<LetterLine>* out) {
  const uint32_t sp = PPC_LOAD_U32(0x82B837B0u);
  float origin = LoadF(base, w + 4);
  size_t first = 0;
  auto close_page = [&] {
    for (size_t i = first; i < out->size(); i++) (*out)[i].count = int(out->size() - first);
    first = out->size();
  };
  for (int i = 0; sp && i < 512; i++) {
    const int32_t v = int32_t(PPC_LOAD_U32(sp + i * 8));
    if (v == -4) {
      close_page();
      return true;
    }
    if (v == -3) {
      close_page();
      origin = LoadF(base, sp + i * 8 + 4);
    } else if (v >= -2) {
      out->push_back({origin, int(out->size() - first), 0});
    } else {
      return false;
    }
  }
  return false;
}

void StoreF(uint8_t* base, uint32_t a, float f) {
  uint32_t u;
  memcpy(&u, &f, 4);
  PPC_STORE_U32(a, u);
}

// Steps over one token of text. Returns the character's Shift-JIS code
// (ASCII as is), or 0 for a control code, setting *code_out to the code
// (e.g. 0x0100 newline, 0x0102 new page); -1 at a byte that isn't text.
int NextToken(const uint8_t*& p, uint16_t* code_out) {
  const uint8_t c = p[0];
  if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc)) {
    *code_out = uint16_t(c << 8 | p[1]);
    p += 2;
    return 1;
  }
  if (c >= 0x20 && c < 0x7f) {
    *code_out = c;
    p += 1;
    return 1;
  }
  const int a = c ? ArgBytes(c, p[1]) : -1;
  if (a < 0) return -1;
  *code_out = uint16_t(c << 8 | p[1]);
  p += 2 + a;
  return 0;
}

// Where a glyph's cell goes for its ink to start at pen, and how far the pen
// then moves (px). Kana and kanji keep the full cell.
void Spacing(uint16_t code, float pen, float* x, float* advance) {
  *x = pen;
  *advance = kCell;
  if (const Ink* ink = FindInk(code)) {
    *x = pen - ink->left;
    *advance = float(ink->right - ink->left + 1) + kGap;
  } else if (code == 0x8140) {
    *advance = kSpace;
  }
}

// Where the last layout call in each window stopped, so a call that goes on
// from there (the dialogue box types one character a call) keeps the pen.
struct PenEnd {
  int row, col;
  float pen;
  int start;  // the column the call started at
};
std::unordered_map<uint32_t, PenEnd> pen_end;

// Proportional x (cells) the layout hook gave each English glyph record, by
// record address: sub_822BEC48 later re-places a run of cells (a title drawn
// larger) on the grid, and the hook puts the spacing back at that scale.
std::unordered_map<uint32_t, float> spaced_x;

// Fields the layout hook laid further right than asked (past the English of
// the field before), by the record they were asked at: the column they went to.
std::unordered_map<uint32_t, int> moved_to;

// English fields the layout hook laid on one row (not typed), by the record of
// their first cell: the column after their last. A field asked inside one
// goes after it (the volume number at the Japanese label's end); the same
// field laid again shorter ("Battle" -> "Field") gets its old tail cleared.
std::unordered_map<uint32_t, int> field_end;

// Option rows laid as one string ("　目標　　体力大　　　体力小", Orders):
// the game colours each option by its Japanese cells (col 5 + 6k, 4 cells).
// The English row has the same options split by double spaces, at other
// cells. Per window row: each Japanese option's cells and its English one's.
struct Segment {
  int j0, j1, e0, e1;  // [start, end) columns
};
// shortcut: a row re-laid with text that has no translation keeps its old
// map; erase on every layout call if a screen mixes the two on one row.
std::unordered_map<uint64_t, std::vector<Segment>> segments;

uint32_t Rec(uint8_t* base, uint32_t w, int col, int row) {
  return PPC_LOAD_U32(w + 284) + (row * PPC_LOAD_U32(w + 276) + col) * 52;
}

// The end of the English field on the row that started before col and runs
// past it, or -1.
int CoveredUntil(uint8_t* base, uint32_t w, int col, int row) {
  int end = -1;
  for (int s = 0; s < col; s++) {
    auto it = field_end.find(Rec(base, w, s, row));
    if (it != field_end.end() && it->second > col) end = std::max(end, it->second);
  }
  return end;
}

// Where a call that styles cells from (col, row) should go: the column the
// layout hook moved that field to.
int MovedCol(uint8_t* base, uint32_t w, int col, int row) {
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  if (col < 0 || row < 0 || row >= rows || col >= cols) return col;
  auto m = moved_to.find(Rec(base, w, col, row));
  return m != moved_to.end() ? m->second : col;
}

// For a call that styles n cells of a field from (col, row) (sub_822BE968,
// sub_822BE820, sub_822BEA10): the column the field was really laid at, and n
// widened to the English the layout hook spaced there (the game counts the
// Japanese): the field's own cells, or the spaced run from a cell inside one.
// True when the field is English the hook spaced.
bool SpacedRun(uint8_t* base, uint32_t w, int* col, int row, int* n) {
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  if (*col < 0 || row < 0 || row >= rows || *col >= cols) return false;
  *col = MovedCol(base, w, *col, row);
  auto spaced = [&](int c) {  // as the layout hook left it (not stale)
    const uint32_t r = Rec(base, w, c, row);
    auto it = spaced_x.find(r);
    return it != spaced_x.end() && LoadF(base, r) == it->second;
  };
  if (*n < 1 || *col + *n > cols || !spaced(*col)) return false;
  if (auto f = field_end.find(Rec(base, w, *col, row)); f != field_end.end()) {
    *n = std::max(*n, std::min(f->second, cols) - *col);
    return true;
  }
  while (*col + *n < cols && spaced(*col + *n)) ++*n;
  return true;
}

// English text (a full-width Latin letter before the terminator) is spaced by
// ink; Japanese keeps the grid, which menus use to line up columns.
bool IsEnglish(const uint8_t* p) {
  uint16_t code;
  for (int i = 0; i < 4096 && *p; i++) {
    const int t = NextToken(p, &code);
    if (t < 0) return false;
    if (t > 0 && code >= 0x8260 && code <= 0x829a) return true;
  }
  return false;
}

// Layout codes that lay out a string in place (sub_822C1FA0's 02 xx cases).
bool IsVariable(uint16_t code) {
  return (code >= 0x0210 && code <= 0x0217) ||
         (code >= 0x0230 && code <= 0x0234);
}

// The string a variable lays out, or 0. 02 10..02 17: a pointer in a slot at
// 0x82C50000 + offset (a name, a button icon). 02 30..02 32: the name (+0) of
// entry id (a global; 0xFFFF = none) in a table, as sub_8217D090 / D868 /
// 82181130 index it (equipment names on the status screen, shop lists).
// 02 33: an entry of table 0 (kind 0) or 1 (else), id and kind two u16 at
// 0x82C4C9A4 (shop and storehouse lists). 02 34: the string at [[0x82B6B6B0]].
// Address of the {021n} slot.
uint32_t VarSlot(int n) {
  static constexpr int kVarSlot[8] = {-8800, -13936, -8960, -9044,
                                      -8980, -8788,  -8816, -8976};
  return 0x82C50000u + kVarSlot[n];
}

uint32_t VarText(uint8_t* base, uint16_t code) {
  struct Table {
    uint32_t id, table, size;
  };
  static constexpr Table kTables[3] = {{0x82C4C994, 0x826E2D30, 44},
                                       {0x82C4DCF4, 0x826DE2F0, 72},
                                       {0x82C4DD9C, 0x826E42E8, 64}};
  uint32_t v = 0;
  if (code >= 0x0210 && code <= 0x0217) {
    v = PPC_LOAD_U32(VarSlot(code - 0x0210));
  } else if (code >= 0x0230 && code <= 0x0232) {
    const Table& t = kTables[code - 0x0230];
    const uint32_t id = PPC_LOAD_U32(t.id);
    if (id != 0xffff) v = PPC_LOAD_U32(t.table + id * t.size);
  } else if (code == 0x0233) {
    const uint32_t id = PPC_LOAD_U16(0x82C4C9A4u);
    const Table& t = kTables[PPC_LOAD_U16(0x82C4C9A6u) ? 1 : 0];
    if (id != 0xffff) v = PPC_LOAD_U32(t.table + id * t.size);
  } else if (code == 0x0234) {
    const uint32_t q = PPC_LOAD_U32(0x82B6B6B0u);
    if (q) v = PPC_LOAD_U32(q);
  }
  return v && MeasureMessage(base + v, 4096) ? v : 0;
}

// The cells the layout lays for 02 03 / 02 04 (a number, format byte f):
// sub_822BEF28's sprintf: f & 0x10 "%0Nd", f & 0x20 "%Nd", else "%d" (N =
// f & 15, at most 8), one cell a character; written as full-width glyphs
// (digits, space, minus) into out. Returns the byte length.
int FormatNumber(uint8_t f, int32_t v, uint8_t* out) {
  const int width = f & 15;
  if ((f & 0x30) && width > 8) return 0;
  char s[16];
  if (f & 0x10) {
    snprintf(s, sizeof s, "%0*d", width, v);
  } else if (f & 0x20) {
    snprintf(s, sizeof s, "%*d", width, v);
  } else {
    snprintf(s, sizeof s, "%d", v);
  }
  int n = 0;
  for (const char* c = s; *c; c++) {
    if (*c == ' ' || *c == '-') {
      out[n++] = 0x81;
      out[n++] = *c == ' ' ? 0x40 : 0x7c;
    } else {
      out[n++] = 0x82;
      out[n++] = uint8_t(0x4f + *c - '0');
    }
  }
  return n;
}

// ZIRIA_CELL_LOG=1: a row's glyph records (debug).
void DumpRow(uint8_t* base, uint32_t w, int row, const char* tag) {
  static const bool log = getenv("ZIRIA_CELL_LOG");
  if (!log) return;
  const int cols = PPC_LOAD_U32(w + 276);
  const uint32_t recs = PPC_LOAD_U32(w + 284);
  fprintf(stderr, "recomp: cells %s w %08x r%d:", tag, w, row);
  for (int c = 0; c < cols; c++) {
    const uint32_t r = recs + (row * cols + c) * 52;
    if (!PPC_LOAD_U32(r + 16)) continue;  // no glyph
    fprintf(stderr, " [%d x%.2f s%.2f/%.2f f%x t%u]", c, LoadF(base, r),
            LoadF(base, r + 8), LoadF(base, r + 12), PPC_LOAD_U32(r + 16),
            PPC_LOAD_U32(r + 48));
  }
  fprintf(stderr, "\n");
}

// ZIRIA_CELL_LOG=1: a cell helper's call (n cells from col), then the row.
void CellLog(uint8_t* base, uint32_t w, int row, const char* tag, int col,
             int n, uint32_t lr) {
  static const bool log = getenv("ZIRIA_CELL_LOG");
  if (!log) return;
  fprintf(stderr, "recomp: call %s w %08x col %d row %d n %d lr %08x\n", tag, w,
          col, row, n, lr);
  DumpRow(base, w, row, tag);
}

// English text, or a variable in it that lays out English (an item name).
bool LaysEnglish(uint8_t* base, const uint8_t* p, const uint8_t* end) {
  if (IsEnglish(p)) return true;
  uint16_t code;
  while (p < end) {
    const int t = NextToken(p, &code);
    if (t < 0) return false;
    if (t == 0 && IsVariable(code)) {
      if (const uint32_t v = VarText(base, code); v && IsEnglish(base + v)) {
        return true;
      }
    }
  }
  return false;
}

// The name plate: row 3 of the dialogue grid, pixel positions (+48 == 2),
// filled from the speaker's name when the message's 05 01 code is laid out.
// The name is the last plain text the expander produced; respace the plate when
// its records still sit a full cell apart, i.e. were just laid out.
void FindPlateName(uint8_t* base, uint32_t w) {
  // ZIRIA_PLATE_LOG: where the window keeps the speaker name (debug).
  static const bool log = getenv("ZIRIA_PLATE_LOG");
  if (!log || plate_name.size() < 6) return;
  const uint8_t* n = reinterpret_cast<const uint8_t*>(plate_name.data());
  for (uint32_t o = 0; o < 0x20000; o++) {
    if (!memcmp(base + w + o, n, 6)) {
      const uint8_t* q = base + w + o;
      fprintf(stderr, "recomp: plate name at w+%x: %02x%02x %02x%02x .. +16 %02x%02x%02x%02x%02x%02x\n",
              o, q[0], q[1], q[2], q[3], q[16], q[17], q[18], q[19], q[20], q[21]);
    }
  }
}

void SpacePlate(uint8_t* base, uint32_t recs) {
  const uint32_t row = recs + 3 * kWideCols * 52;
  uint16_t codes[kWideCols];
  int n = 0;
  const uint8_t* p =
      reinterpret_cast<const uint8_t*>(plate_name.data());
  const uint8_t* const end = p + plate_name.size();
  uint16_t code;
  while (p < end && n < kWideCols) {
    const int t = NextToken(p, &code);
    if (t < 0) return;
    if (t > 0) codes[n++] = code;
  }
  // The plate's glyphs: consecutive records from the row's start, pixel
  // positions (+48 == 2) a step apart while just laid (the plate may be
  // drawn scaled); a space is a blank record (+48 == 1).
  auto type = [&](int k) { return PPC_LOAD_U32(row + k * 52 + 48); };
  int m = 0;
  while (m < n && (type(m) == 1 || type(m) == 2)) m++;
  if (m != n || n < 2 || type(0) != 2) return;
  int second = 1;
  while (second < m && type(second) != 2) second++;
  if (second == m) return;
  const float x0 = LoadF(base, row);
  const float step = (LoadF(base, row + second * 52) - x0) / second;
  if (step <= 0) return;
  std::vector<float> now(m);
  for (int k = 0; k < m; k++) now[k] = LoadF(base, row + k * 52);
  if (now == plate_spaced) return;  // ours
  for (int k = 1; k < m; k++) {
    if (type(k) == 2 && std::fabs(now[k] - (x0 + k * step)) > 0.5f) {
      return;  // not freshly laid
    }
  }
  float pen = 0;
  for (int k = 0; k < m; k++) {
    float x, advance;
    Spacing(codes[k], pen, &x, &advance);
    if (type(k) == 2) now[k] = x0 + x * step / kCell;
    StoreF(base, row + k * 52, now[k]);
    pen += advance;
  }
  plate_spaced = now;
}

}  // namespace

// ZIRIA_DRAW_LOG=1: every distinct text the three glyph routines get, with
// its window grid, as `recomp: draw FN cols rows cell key HEX` (decode with
// tools/drawlog.py). For finding menu, item and battle text.
namespace {

const bool draw_log = getenv("ZIRIA_DRAW_LOG");

// Bytes of text at a before its terminator (a 00 that isn't a code's), or 0.
uint32_t TextLength(XCtx* x, uint32_t a) {
  auto* heap = x->kernel_state->memory()->LookupHeap(a);
  if (!heap || !heap->IsPageCommitted(a)) return 0;
  // Read at most to the end of the next page (stack buffers sit near the top).
  if (!heap->IsPageCommitted((a | 0xfff) + 1)) {
    if ((a & 0xfff) > 0xe00) return 0;
  }
  const uint8_t* const s = x->virtual_membase + a;
  const uint8_t* p = s;
  uint16_t code;
  bool wide = false;
  while (p - s < 500 && *p) {
    if (NextToken(p, &code) < 0) {
      // An unknown code: log what came before it, then the bytes up to 00.
      while (p - s < 500 && *p) p++;
      break;
    }
    wide |= code >= 0x8100;
  }
  return *p == 0 && wide ? uint32_t(p - s) : 0;
}

uint32_t Load32(XCtx* x, uint32_t a) {
  uint32_t v;
  memcpy(&v, x->virtual_membase + a, 4);
  return __builtin_bswap32(v);
}

void LogDraw(XCtx* x, const char* fn, uint32_t w, uint32_t a, int col = 0,
             int row = 0) {
  static std::unordered_set<uint64_t> seen;
  const uint32_t n = TextLength(x, a);
  if (!n) return;
  const uint8_t* p = x->virtual_membase + a;
  const uint32_t cols = w ? Load32(x, w + 276) : 0;
  const uint32_t rows = w ? Load32(x, w + 280) : 0;
  const uint32_t cell = w ? Load32(x, w + 272) : 0;
  const uint64_t key = Fnv64(p, n) ^ (uint64_t(cols) << 40 | rows << 20 | cell) ^
                       (uint64_t(col) << 52 | uint64_t(row) << 58);
  if (!seen.insert(key ^ Fnv64(reinterpret_cast<const uint8_t*>(fn), strlen(fn))).second) return;
  std::string hex;
  char b[3];
  for (uint32_t i = 0; i < n; i++) {
    snprintf(b, 3, "%02x", p[i]);
    hex += b;
  }
  fprintf(stderr, "recomp: draw %s %08x %u %u %u %08x %s %d %d\n", fn, w, cols,
          rows, cell, a, hex.c_str(), col, row);
}

}  // namespace

// Draws r5 strings from the pointer array r4 into object r3 (field menu
// command list, money and time labels, status equipment names, the save
// confirmation). Pass a copy of the array with translated strings.
PPC_FUNC_IMPL(__imp__sub_821C5508);
PPC_FUNC(sub_821C5508) {
  XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  const int n = ctx.r5.s32;
  if (draw_log) {
    static int calls = 0;
    if (calls++ < 40) {
      const uint32_t p0 = n > 0 ? PPC_LOAD_U32(ctx.r4.u32) : 0;
      fprintf(stderr, "recomp: 5508 r4 %08x n %d first %08x lr %08x\n",
              ctx.r4.u32, n, p0, uint32_t(ctx.lr));
    }
  }
  if (n > 0 && n <= 64) {
    static uint32_t scratch = 0;
    if (!scratch) {
      scratch = x->kernel_state->memory()->SystemHeapAlloc(64 * 4 * 4);
    }
    static uint32_t slot = 0;
    const uint32_t arr = scratch + (slot++ % 4) * 64 * 4;
    bool changed = false;
    for (int i = 0; i < n; i++) {
      const uint32_t sp = PPC_LOAD_U32(ctx.r4.u32 + i * 4);
      uint32_t t = sp ? Translate(x, sp, false) : 0;
      if (!t && sp) t = TranslateRuns(x, sp);
      if (draw_log && sp) LogDraw(x, "5508", 0, sp);
      PPC_STORE_U32(arr + i * 4, t ? t : sp);
      changed |= t != 0;
    }
    if (changed) ctx.r4.u64 = arr;
  }
  __imp__sub_821C5508(ctx, base);
}

PPC_FUNC_IMPL(__imp__sub_822C5108);
PPC_FUNC(sub_822C5108) {
  if (draw_log) {
    static int calls = 0;
    if (calls++ < 40) {
      fprintf(stderr, "recomp: 5108 r3 %08x r4 %08x r5 %08x r6 %08x lr %08x\n",
              ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, uint32_t(ctx.lr));
    }
    XCtx* x = reinterpret_cast<RecompFrame*>(&ctx)->x;
    for (uint32_t a : {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                       ctx.r7.u32, ctx.r8.u32}) {
      LogDraw(x, "5108", 0, a);
    }
  }
  __imp__sub_822C5108(ctx, base);
}

// Sizes a window's glyph grid (window, cols, rows, cell px). The dialogue box
// asks for 22 x 4; proportional English fits about twice as many letters a
// line, so it gets more columns (the layout drops any past the last). Other
// grids get twice their columns too, within the window's vertex buffer
// (window +296, 0x13100 bytes: 600 glyphs; the save list uses all of them).
constexpr int kMaxGlyphs = 600;

int WideCols(int cols, int rows) {
  if (cols == kDialogueCols && rows == kDialogueRows) return kWideCols;
  // English has up to ~3x the characters of the Japanese (windows sized by
  // pixel width, sub_822BF430, are narrower than their letter count); tiny
  // grids (a 3-cell name box) need more still: Tsunade is 7.
  if (rows <= 0) return cols;
  for (int k : {3, 2}) {
    const int wide = std::min(std::max(cols * k, cols + 6), kWideCols);
    if (wide * rows <= kMaxGlyphs) return std::max(wide, cols);
  }
  return cols;
}

// A window's grid was (re)made: what the hooks remember about its cells
// belongs to text laid there before. Windows are reused (the title menu, the
// money panel and the place-name banner share one), and stale field ends moved
// fields of the next screen (save list "1 0", "23: 5 5" over the place name).
void ForgetWindow(uint8_t* base, uint32_t w) {
  const uint32_t lo = PPC_LOAD_U32(w + 284);
  const uint32_t hi = lo + PPC_LOAD_U32(w + 276) * PPC_LOAD_U32(w + 280) * 52;
  auto drop = [&](auto& m) {
    for (auto it = m.begin(); it != m.end();) {
      it = it->first - lo < hi - lo ? m.erase(it) : std::next(it);
    }
  };
  drop(spaced_x);
  drop(moved_to);
  drop(field_end);
  pen_end.erase(w);
  for (auto it = segments.begin(); it != segments.end();) {
    it = it->first >> 16 == w ? segments.erase(it) : std::next(it);
  }
}

float TextWidth(const uint8_t* p, int* cells);

PPC_FUNC_IMPL(__imp__sub_822BE4A8);
PPC_FUNC(sub_822BE4A8) {
  const uint32_t w = ctx.r3.u32;
  int cols = WideCols(ctx.r4.s32, ctx.r5.s32);
  if (uint32_t(ctx.lr) == 0x821AC4F8u) {
    // The place-name banner (sub_821AC450, name at r28) sizes its grid by
    // the Japanese name: 土浦城 = 5 cells cut "Tsuchiura Castle" to 15
    // letters. A 32-cell grid hid the banner: the name + 2.
    XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
    if (const uint32_t t = Translate(x, ctx.r28.u32, false)) {
      int cells;
      TextWidth(base + t, &cells);
      cols = std::max(cols, cells + 2);
    }
  }
  ctx.r4.u64 = cols;
  __imp__sub_822BE4A8(ctx, base);
  ForgetWindow(base, w);
}

// Creates a text window (r5 cols, r6 rows, f3 cell px, ...) whose frame is
// sized from its columns; widen only the glyph grid afterwards, so the frame
// keeps its size.
PPC_FUNC_IMPL(__imp__sub_822C1E10);
PPC_FUNC(sub_822C1E10) {
  if (uint32_t(ctx.lr) == 0x821D13E0u) {
    // Battle move banner (sub_821D12E8, name r28, optional suffix r27): the
    // frame is the Japanese length + 2 cells and clips the text, so 突進
    // showed "Charg". Size it by the English width.
    XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
    float px = 0;
    int cells;
    for (const uint32_t a : {ctx.r28.u32, ctx.r27.u32}) {
      if (!a) continue;
      const uint32_t t = Translate(x, a, false);
      px += TextWidth(base + (t ? t : a), &cells);
    }
    ctx.r5.s64 = std::max(ctx.r5.s32, int(std::ceil(px / kCell)) + 2);
  } else if (uint32_t(ctx.lr) == 0x821ADB74u) {
    // Event choice box (opcode 0x113): r5 = longest Japanese option + 1
    // cells, r6 options, copied by opcode 0x112 into 68-byte entries at
    // r3 + 4. The boat's 土浦/潮来村/やめる box ran past its frame.
    XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
    float widest = 0;
    int cells;
    for (int i = 0; i < ctx.r6.s32 && i < 10; i++) {
      const uint32_t a = ctx.r3.u32 + 4 + i * 68;
      if (const uint32_t t = Translate(x, a, false)) {
        widest = std::max(widest, TextWidth(base + t, &cells));
      }
    }
    ctx.r5.s64 = std::max(ctx.r5.s32, int(std::ceil(widest / kCell)) + 1);
  }
  const uint32_t made_lr = uint32_t(ctx.lr);
  __imp__sub_822C1E10(ctx, base);
  const uint32_t w = ctx.r3.u32;
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  if (draw_log) {
    fprintf(stderr, "recomp: window %08x %dx%d lr %08x\n", w, cols, rows, made_lr);
  }
  const int wide = WideCols(cols, rows);
  if (wide != cols) {
    const PPCContext saved = ctx;
    ctx.r4.u64 = wide;
    ctx.r5.u64 = rows;
    ctx.f1.f64 = LoadF(base, w + 272);
    __imp__sub_822BE4A8(ctx, base);
    ForgetWindow(base, w);
    ctx = saved;
  }
}

// Who can use an item or scroll: the game strcats each user's mark (自 綱 大,
// at 0x82070540/3C/38) into a 7-byte buffer, drawn as one string (a pair like
// 自綱 has no translation). Build the English instead, in buffers of our own:
// full names ("Ziria, Tsunade") and initials ("Z/T") for a row too full.
uint32_t users_full = 0, users_short = 0;

PPC_FUNC_IMPL(__imp__sub_8219AED0);
PPC_FUNC(sub_8219AED0) {
  __imp__sub_8219AED0(ctx, base);
  XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  if (!users_full) {
    users_full = x->kernel_state->memory()->SystemHeapAlloc(256);
    users_short = users_full + 128;
  }
  static constexpr uint32_t kMarks[3] = {0x82070540u, 0x8207053Cu, 0x82070538u};
  std::string full, initials;
  for (const uint8_t* p = base + ctx.r3.u32; p[0] && p[1]; p += 2) {
    for (uint32_t m : kMarks) {
      if (memcmp(p, base + m, 2)) continue;
      const uint32_t t = Translate(x, m, false);
      if (!t) break;
      const std::string name(reinterpret_cast<const char*>(base + t),
                             MeasureMessage(base + t, 64));
      if (!full.empty()) {
        full += "\x81\x43\x81\x40";  // "，　"
        initials += "\x81\x5e";      // "／"
      }
      full += name;
      initials += name.substr(0, 2);  // one full-width letter
    }
  }
  if (full.empty() || full.size() > 120) return;  // untranslated: leave it
  memcpy(base + users_full, full.c_str(), full.size() + 1);
  memcpy(base + users_short, initials.c_str(), initials.size() + 1);
  ctx.r3.u64 = users_full;
}

// Splits a one-line text laid from col into runs of glyphs: Japanese at any
// full-width space, English at two or more. False if it has other codes.
bool Runs(const uint8_t* p, int col, int min_gap, std::vector<std::pair<int, int>>* out) {
  uint16_t code;
  int spaces = 0, start = -1;
  for (const uint8_t* end = p + MeasureMessage(p, 4096); p < end; col++) {
    const int t = NextToken(p, &code);
    if (t < 0) return false;
    if (t == 0) {
      col--;  // no cell
      if (code >> 8 != 0x03) return false;  // colours only
      continue;
    }
    if (code == 0x8140) {
      if (++spaces == min_gap && start >= 0) {
        out->push_back({start, col - min_gap + 1});
        start = -1;
      }
      continue;
    }
    if (start < 0) start = col;
    spaces = 0;
  }
  if (start >= 0) out->push_back({start, col - spaces});
  return true;
}

void MapSegments(uint8_t* base, uint32_t w, int col, int row, uint32_t ja, uint32_t en) {
  const uint64_t key = uint64_t(w) << 16 | uint32_t(row & 0xffff);
  segments.erase(key);
  std::vector<std::pair<int, int>> j, e;
  if (!Runs(base + ja, col, 1, &j) || !Runs(base + en, col, 2, &e) ||
      j.size() != e.size() || j.empty()) {
    return;
  }
  auto& v = segments[key];
  for (size_t i = 0; i < j.size(); i++) {
    v.push_back({j[i].first, j[i].second, e[i].first, e[i].second});
  }
}

// A colouring call's cells [col, col + n) in Japanese, mapped onto the
// English options they cover. False if the row has no map or no option there.
bool MapColour(uint32_t w, int row, int* col, int* n) {
  auto it = segments.find(uint64_t(w) << 16 | uint32_t(row & 0xffff));
  if (it == segments.end()) return false;
  int e0 = -1, e1 = -1;
  for (const Segment& s : it->second) {
    if (s.j0 >= *col && s.j1 <= *col + *n) {
      if (e0 < 0) e0 = s.e0;
      e1 = s.e1;
    }
  }
  if (e0 < 0) return false;
  *col = e0;
  *n = e1 - e0;
  return true;
}

// Width (px) the layout hook gives English text; *cells: the cells it takes.
float TextWidth(const uint8_t* p, int* cells) {
  float pen = 0, x, advance;
  uint16_t code;
  *cells = 0;
  for (const uint8_t* end = p + MeasureMessage(p, 4096); p < end;) {
    const int t = NextToken(p, &code);
    if (t < 0) break;
    if (t == 0) continue;
    Spacing(code, pen, &x, &advance);
    pen += advance;
    ++*cells;
  }
  return pen;
}

// Map labels (X on a province map, sub_821A0000): each place name is laid
// twice on its row of a 20-column grid, the shadow at col 0 and the text at
// col 10, then each character is placed at 30 px steps, the shadow 2 px down
// and right (sub_822BE6C8 one cell a call, lr 821A03C8 shadow, 821A03FC
// text). English gets proportional x, aligned by its own width; a name longer
// than one copy's 10 cells is laid alone in both halves, without a shadow.
bool MapLabelAlone(uint8_t* base, uint32_t text) {
  int cells;
  TextWidth(base + text, &cells);
  return cells > 10 && IsEnglish(base + text);
}

// False when the call places nothing (the text copy of a lone label).
bool MapLabelCell(PPCContext& ctx, uint8_t* base) {
  const bool shadow = uint32_t(ctx.lr) == 0x821A03C8u;
  const uint32_t entry = PPC_LOAD_U32(ctx.r28.u32 + 4 * ctx.r5.u32);
  const uint32_t text = PPC_LOAD_U32(entry + 48);
  if (!IsEnglish(base + text)) return true;
  const bool alone = MapLabelAlone(base, text);
  if (alone && !shadow) return false;  // no copy at col 10
  const int k = ctx.r4.s32 - (shadow ? 0 : 10);
  float pen = 0, at = 0, advance;
  uint16_t code;
  int i = 0;
  for (const uint8_t *p = base + text, *end = p + MeasureMessage(p, 4096); p < end;) {
    const int t = NextToken(p, &code);
    if (t < 0) break;
    if (t == 0) continue;
    Spacing(code, pen, &at, &advance);
    if (i++ == k) break;
    pen += advance;
  }
  int cells;
  const float width = TextWidth(base + text, &cells);
  const float step = float(int32_t(PPC_LOAD_U32(ctx.r26.u32 - 1168)) - 6);
  // Aligned as the game aligned the Japanese width (cells x step): type 0
  // centred on the place, 1 left of its icon, else right of it.
  const uint32_t type = PPC_LOAD_U32(entry + 24);
  const float slack = cells * step - width;
  const float shift = type == 0 ? slack / 2 : type == 1 ? slack : 0;
  float x = float(ctx.f1.f64) - k * step + shift + at;
  if (alone) {  // the text's place and colour instead of the shadow's
    x -= 2;
    ctx.f2.f64 = ctx.f31.f64;
    ctx.r10.u64 = ctx.r25.u64;
  }
  ctx.f1.f64 = x;
  return true;
}

// The scroll list (Scrolls menu, Status page 2; sub_8219E430): two names a
// row, 4 cells apart, in a window 7 cells wide: made for 3 kanji. The names
// it laid (lr 8219E678), for the pass after it that moves the second column
// past the widest first name, widens the frame and moves the cursor's column.
struct ListField {
  uint32_t w;
  int row, asked, c0, c1;  // asked column; cells [c0, c1) it was laid in
  float width;             // px
};
std::vector<ListField> list_fields;

// Lays out the text at r6 into cell (r4 column, r5 row) of window r3 and
// returns where it stopped. The dialogue box calls it once a character as the
// text types out; a newline or page break in that stretch moves the layout
// to the start of the next row or page.
PPC_FUNC_IMPL(__imp__sub_822BE518);
PPC_FUNC_IMPL(__imp__sub_822C1FA0);
PPC_FUNC(sub_822C1FA0) {
  // Menus, items and system lines come straight from the executable.
  XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  const uint32_t lr = uint32_t(ctx.lr);
  float lead = 0;  // px past the column the pen starts at
  if ((uint32_t(ctx.lr) == 0x821A016Cu || uint32_t(ctx.lr) == 0x821A0190u) &&
      MapLabelAlone(base, ctx.r6.u32)) {
    // A map label too long for one copy: the text alone in both halves.
    if (uint32_t(ctx.lr) == 0x821A0190u) {
      ctx.r3.u64 = 0;
      return;
    }
    ctx.r7.u64 = ctx.r25.u64;  // the text's colour, not the shadow's
  }
  // A row's option map is for the text MapSegments saw: any other text laid
  // there since must not use it ("Use Young Grass o      n whom?").
  // (Text laid at or before the options' first column: it replaces them.)
  if (!(ctx.r8.u32 & 1)) {
    auto old = segments.find(uint64_t(ctx.r3.u32) << 16 | uint32_t(ctx.r5.u32 & 0xffff));
    if (old != segments.end() && (old->second.empty() || ctx.r4.s32 <= old->second[0].j0)) {
      segments.erase(old);
    }
  }
  if (users_full && ctx.r6.u32 == users_full && !(ctx.r8.u32 & 1)) {
    // The users list: drawn right-aligned where the Japanese field (3 cells)
    // ended; initials when the names would run into the text before them.
    // Its cells (a name takes more than the 3 asked for) go after the field
    // before it, and on the scroll row past "(Battle)", laid next at the asked
    // column + 4, twice, 8 cells: drawing doesn't depend on the cells used.
    const int asked = ctx.r4.s32;
    const float right = (asked + 3) * kCell;
    auto last = pen_end.find(ctx.r3.u32);
    const bool after = last != pen_end.end() && last->second.row == ctx.r5.s32;
    const float floor_px = after ? last->second.pen + kCell / 2 : 0;
    const int first = std::max(after ? last->second.col : 0,
                               asked + (uint32_t(ctx.lr) == 0x8219E084u ? 16 : 0));
    int cells;
    float start = right - TextWidth(base + users_full, &cells);
    if (start < floor_px || first + cells > int(PPC_LOAD_U32(ctx.r3.u32 + 276))) {
      ctx.r6.u64 = users_short;
      start = std::max(floor_px, right - TextWidth(base + users_short, &cells));
    }
    ctx.r4.u64 = first;
    lead = start - first * kCell;
  } else if (uint32_t t = Translate(x, ctx.r6.u32, false)) {
    if (!(ctx.r8.u32 & 1)) MapSegments(base, ctx.r3.u32, ctx.r4.s32, ctx.r5.s32, ctx.r6.u32, t);
    ctx.r6.u64 = t;
  } else if (!(ctx.r8.u32 & 1)) {  // not typing: the dialogue is done above
    if (auto ja = japanese_of.find(ctx.r6.u32); ja != japanese_of.end()) {
      MapSegments(base, ctx.r3.u32, ctx.r4.s32, ctx.r5.s32, ja->second, ctx.r6.u32);
    } else if (uint32_t r = TranslateRuns(x, ctx.r6.u32)) {
      ctx.r6.u64 = r;
    }
  }
  const uint32_t w = ctx.r3.u32, text = ctx.r6.u32;
  // {0210}..{0217} slots the text lays (menu messages: "X used Y"): a name
  // with ruby, Japanese or English, is swapped for its English without the
  // ruby while this call runs.
  struct SlotSwap {
    uint8_t* base;
    uint32_t addr[8], old[8];
    int n = 0;
    ~SlotSwap() {
      while (n--) PPC_STORE_U32(addr[n], old[n]);
    }
  } swap{base};
  // A slot may hold a message that names other slots (the item-use lines are
  // laid as {0213}{0214}, {0213} = "{0210} used {0212}!"): two levels.
  std::function<void(uint32_t, int)> scan = [&](uint32_t t, int depth) {
    for (uint32_t i = 0, len = MeasureMessage(base + t, 4096); i + 1 < len;) {
      const uint8_t c = base[t + i], s2 = base[t + i + 1];
      if (c == 0x02 && s2 >= 0x10 && s2 <= 0x17 && swap.n < 8) {
        const uint32_t slot = VarSlot(s2 - 0x10), v = PPC_LOAD_U32(slot);
        bool seen = false;
        for (int k = 0; k < swap.n; k++) seen |= swap.addr[k] == slot;
        if (getenv("ZIRIA_LAYOUT_LOG") && v) {
          std::string hex;
          char hb[3];
          for (uint32_t q = 0, m = MeasureMessage(base + v, 256); q < m; q++) {
            snprintf(hb, 3, "%02x", base[v + q]);
            hex += hb;
          }
          fprintf(stderr, "recomp: slot %02x -> %08x %s\n", s2, v, hex.c_str());
        }
        if (uint32_t r = !seen && v && TextLength(x, v) ? StableRuns(x, v) : 0) {
          swap.addr[swap.n] = slot;
          swap.old[swap.n++] = v;
          PPC_STORE_U32(slot, r);
        } else if (v && depth < 2 && TextLength(x, v)) {
          scan(v, depth + 1);
        }
      }
      i += (c < 0x20 || c == 0x7f) ? 2 + std::max(0, ArgBytes(c, s2))
           : ((c >= 0x81 && c <= 0x9f) || c >= 0xe0) ? 2 : 1;
    }
  };
  scan(text, 0);
  // Typing: a call at the end of one slot's text goes on into the text that
  // named it, which is not seen from here ("{0213}{0214}", {0214} naming
  // {0211}): every slot.
  if (ctx.r8.u32 & 1) {
    static const uint8_t all[] = {2, 0x10, 2, 0x11, 2, 0x12, 2, 0x13, 2, 0x14,
                                  2, 0x15, 2, 0x16, 2, 0x17, 0, 0};
    static uint32_t all_at = 0;
    if (!all_at) {
      all_at = x->kernel_state->memory()->SystemHeapAlloc(sizeof all);
      memcpy(base + all_at, all, sizeof all);
    }
    scan(all_at, 1);
  }
  int col = ctx.r4.s32, row = ctx.r5.s32;
  // Flag 1 (the dialogue box, typing): a newline goes to column 0 and calls
  // go on from the last one; else to the column the call started at.
  const bool typing = ctx.r8.u32 & 1;
  // The cells a field starts at may still hold the English of the field
  // before it on the row (a shop item name longer than its 9 Japanese cells
  // runs into the price's). Lay this one in the cells after that run, drawn
  // where it was meant to be (pen_col).
  const int pen_col = col;
  const uint32_t asked = PPC_LOAD_U32(w + 284) + (row * PPC_LOAD_U32(w + 276) + col) * 52;
  moved_to.erase(asked);
  bool moved = false;
  if (!typing) {
    const int covered = CoveredUntil(base, w, col, row);
    if (covered > col && covered < int(PPC_LOAD_U32(w + 276))) {
      col = covered;
      ctx.r4.u64 = col;
      moved_to[asked] = col;
      moved = true;
    }
  }
  const int start_col = col, start_row = row;
  if (draw_log) {
    char fn[16];
    snprintf(fn, sizeof fn, "1FA0@%08X", uint32_t(ctx.lr));
    LogDraw(x, fn, w, text, col, row);
  }
  __imp__sub_822C1FA0(ctx, base);
  if (row == kDialogueRows - 1 && PPC_LOAD_U32(w + 276) == kWideCols &&
      PPC_LOAD_U32(w + 280) == kDialogueRows) {
    plate_name.assign(reinterpret_cast<const char*>(base + text),
                      MeasureMessage(base + text, 64));
  }
  // It returns where it stopped, or 0 when it laid out the whole text.
  uint32_t stop =
      ctx.r3.u32 ? ctx.r3.u32 : text + MeasureMessage(base + text, 4096);
  // Typing into a slot's string ("{0212} scroll!"): it laid the string's first
  // character and returned a pointer inside the string. Follow that one.
  uint32_t entered = 0;
  if (typing && stop - text > 4096 && IsVariable(PPC_LOAD_U16(text))) {
    const uint32_t v = VarText(base, PPC_LOAD_U16(text));  // swapped still
    if (v && stop - v <= 4096) {
      entered = v;
      stop = text + 2;
    }
  } else if (typing && stop - text > 4096 && !PPC_LOAD_U16(text) && base[stop - 2] >= 0x81) {
    // Leaving one (called at its end): it laid the next character of the
    // text that named the slot ("{0212}!").
    entered = stop - 2;
    stop = text + 2;
  }
  if (getenv("ZIRIA_LAYOUT_LOG") && stop > text) {
    const uint32_t r = PPC_LOAD_U32(w + 284) +
                       (row * PPC_LOAD_U32(w + 276) + col) * 52;
    fprintf(stderr, "recomp: layout w %08x col %d row %d flags %x ret %08x n %u type %u x %g\n",
            w, col, row, ctx.r8.u32 & 0xff, ctx.r3.u32, stop - text,
            PPC_LOAD_U32(r + 48), LoadF(base, r));
    const uint16_t c = PPC_LOAD_U16(text);
    if (IsVariable(c)) {
      fprintf(stderr, "recomp: layout var %04x -> %08x id %08x\n", c,
              VarText(base, c), PPC_LOAD_U32(0x82C4DCF4u));
    }
  }
  auto it = pen_end.find(w);
  // Typing on from an English call: the tail ("？") may have no Latin letter
  // but must follow the pen, or it lands on its grid column.
  // One cell on (the call that typed a space laid no English and was not
  // followed): "X used the  <name>  scroll!" put each part on its grid column.
  const int skipped = it != pen_end.end() ? col - it->second.col : -1;
  const bool goes_on = typing && col > 0 && it != pen_end.end() &&
                       it->second.row == row && (skipped == 0 || skipped == 1);
  // A field after English on the same row (a shop price after the item
  // name) is spaced too, whatever it holds, so the row reads as one line.
  // A field moved past English is laid in other cells, so it must be drawn
  // back where it was asked whatever it holds.
  // Not the save confirm's play time after "Now" (lr 8225C364): the game
  // closes up its digits itself (sub_822BE968, -16 px a cell).
  const bool follows = !typing && lr != 0x8225C364u &&
                       (moved || (it != pen_end.end() &&
                                             it->second.row == row &&
                                             it->second.start < pen_col));
  if (stop <= text || stop - text > 4096 ||
      (!goes_on && !follows && !LaysEnglish(base, base + text, base + stop))) {
    if (!typing) field_end.erase(Rec(base, w, start_col, start_row));
    return;
  }
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  const uint32_t recs = PPC_LOAD_U32(w + 284);
  const bool dialogue = cols == kWideCols && rows == kDialogueRows;
  // Vertical text (letters, sub_821C1778): the layout put the cell's x at its
  // line (39 - line, right to left) and y at its character. English is
  // re-placed horizontally in the same cells, so the game's per-line fade and
  // its pages still apply: x along the pen, y the line on its page.
  const uint32_t r0 = Rec(base, w, start_col, start_row);
  const bool vertical = start_row < rows && start_col < cols &&
                        PPC_LOAD_U32(r0 + 16) && PPC_LOAD_U32(r0 + 48) != 2 &&
                        LoadF(base, r0) != float(start_col);
  std::vector<LetterLine> letter;
  if (vertical && !LetterPages(base, w, &letter)) {
    return;  // no script to place pages by: left as the game laid it
  }
  float pen = goes_on ? it->second.pen + skipped * kSpace : pen_col * kCell + lead;
  const uint8_t* p = base + (entered ? entered : text);
  const uint8_t* end = entered ? base + ctx.r3.u32 : base + stop;
  uint16_t code;
  // Each line of a field (not typed): clear what it held past its new end
  // (shorter than before: "Battle" -> "Field"; the game clears the Japanese
  // length, if at all), then keep where it ends.
  auto end_line = [&](int line, int end) {
    if (typing || dialogue || vertical || line < 0 || line >= rows) return;
    const uint32_t first = Rec(base, w, start_col, line);
    auto old = field_end.find(first);
    if (old != field_end.end() && old->second > end && old->second <= cols) {
      const PPCContext saved = ctx;
      ctx.r3.u64 = w;
      ctx.r4.u64 = end;
      ctx.r5.u64 = line;
      ctx.r6.u64 = old->second - end;
      ctx.r7.u64 = 1;
      __imp__sub_822BE518(ctx, base);
      ctx = saved;
    }
    field_end[first] = end;
  };
  // An option row: each English option starts no further left than its
  // Japanese one did, so the columns, the cursor and the colours line up.
  const auto seg_it = segments.find(uint64_t(w) << 16 | uint32_t(start_row & 0xffff));
  const std::vector<Segment>* const segs =
      !typing && seg_it != segments.end() ? &seg_it->second : nullptr;
  // Variables lay out a string in place; follow it like the layout does.
  const uint8_t* resume = nullptr;
  const uint8_t* resume_end = nullptr;
  for (;;) {
    if (p >= end) {
      if (!resume) break;
      p = resume;
      end = resume_end;
      resume = nullptr;
      continue;
    }
    const int t = NextToken(p, &code);
    if (t < 0) break;
    if (t == 0 && code >= 0x0200 && code <= 0x0204 && !resume) {
      // A number the layout formats itself (sub_822BEF28): follow its digits.
      // 02 00/03 and 02 01/04 read the same slots (03/04 also set a flag);
      // the boat fare's {0200} people, {0201} ryo shifted every letter after.
      static uint8_t digits[32];
      static constexpr uint32_t kNumber[5] = {0x82C4DCC8u, 0x82C4DCF8u, 0x82C4C99Cu,
                                              0x82C4DCC8u, 0x82C4DCF8u};
      const uint32_t v = PPC_LOAD_U32(kNumber[code - 0x0200]);
      const int n = FormatNumber(p[-2], int32_t(v), digits);
      resume = p;
      resume_end = end;
      p = digits;
      end = digits + n;
      continue;
    }
    if (t == 0 && IsVariable(code) && !resume) {
      if (const uint32_t v = VarText(base, code)) {
        resume = p;
        resume_end = end;
        p = base + v;
        end = p + MeasureMessage(p, 4096);
        continue;
      }
      if (code >= 0x0230) continue;  // no entry: nothing laid
      code = 0x0400;  // laid as one cell (a button icon) all the same
    }
    if (t == 0) {
      if (code == 0x0100) {
        end_line(row, col);
        row += 1;
        col = typing ? 0 : start_col;
        pen = (typing ? 0 : pen_col) * kCell;
      } else if (code == 0x0102) {
        row = 0;
        col = 0;
        pen = 0;
      }
      if (code >> 8 != 0x04) continue;  // 04 xx: a button icon, one cell
    }
    if (row < 0 || row >= rows || (dialogue && row == kDialogueRows - 1)) {
      break;
    }
    if (col < 0 || col >= cols) {  // the layout dropped it
      col += 1;
      continue;
    }
    const uint32_t rec = recs + (row * cols + col) * 52;
    if (segs && row == start_row) {
      // Not a row's label ("　目標" indented one cell): English labels are
      // longer and the cursor sits before the first option.
      for (size_t k = segs->size() > 1 ? 1 : 0; k < segs->size(); k++) {
        if ((*segs)[k].e0 == col) pen = std::max(pen, (*segs)[k].j0 * kCell);
      }
    }
    float x, advance;
    Spacing(code, pen, &x, &advance);
    if (vertical) {
      if (row >= int(letter.size())) break;  // past the script: never shown
      const LetterLine& l = letter[row];
      StoreF(base, rec, (kLetterMargin + x - l.origin) / kLetterUnitX);
      StoreF(base, rec + 4,
             l.index * std::min(kLetterLine, kLetterHeight / std::max(1, l.count - 1)));
    } else if (PPC_LOAD_U32(rec + 48) == 2) {
      // Pixel position (name plate, centred menus): the layout put it a full
      // cell a column from the row's start.
      StoreF(base, rec, LoadF(base, rec) - col * kCell + x);
    } else {
      StoreF(base, rec, x / kCell);
      spaced_x[rec] = x / kCell;
    }
    pen += advance;
    col += 1;
  }
  pen_end[w] = {row, col, pen, goes_on ? it->second.start : start_col};
  end_line(row, col);
  if (lr == 0x8219E678u || lr == 0x821D6EF4u || lr == 0x821D6F44u) {
    list_fields.push_back({w, start_row, pen_col, start_col, col, pen - pen_col * kCell});
  }
  DumpRow(base, w, row, "1FA0");
  if (dialogue) {
    FindPlateName(base, w);
    SpacePlate(base, recs);
  }
}

// Spreads the two-column list just laid (list_fields): names asked at columns
// c1 and c2, each made for name_cells kanji; with costs, a number 3 cells
// after each name. The second column moves past the widest first name, the
// frame grows by as much and the cursor's column step too.
void SpreadList(uint8_t* base, int c1, int c2, int name_cells, bool costs,
                float* width0, float* step0) {
  if (list_fields.empty()) return;
  const uint32_t w = list_fields[0].w;
  float w1 = 0, w2 = 0;
  for (const ListField& f : list_fields) {
    if (f.asked == c1) w1 = std::max(w1, f.width);
    if (f.asked == c2) w2 = std::max(w2, f.width);
  }
  const float room = name_cells * kCell;
  const float pad = costs ? 0.8f * kCell : 0;  // the cost clear of the cursor
  const float shift2 = std::max(0.f, w1 + (costs ? 0 : kCell / 2) - room) + pad;
  auto move = [&](const ListField& f, float dx) {  // dx in cells
    for (int c = f.c0; c < f.c1; c++) {
      const uint32_t rec = Rec(base, w, c, f.row);
      const float x = LoadF(base, rec) + dx;
      StoreF(base, rec, x);
      spaced_x[rec] = x;
    }
  };
  for (const ListField& f : list_fields) {
    if (f.w != w || f.c1 <= f.c0) continue;
    if (f.asked == c2) {
      move(f, shift2 / kCell);
    } else if (costs && (f.asked == c1 + 3 || f.asked == c2 + 3)) {
      // Its last digit 0.9 cell after the name's room.
      const bool second = f.asked == c2 + 3;
      const float last = (second ? c2 + shift2 / kCell : c1) +
                         std::max(room, second ? w2 : w1) / kCell + 0.9f;
      move(f, last - LoadF(base, Rec(base, w, f.c1 - 1, f.row)));
    }
  }
  // (The game's own width and step: as first seen, the window is reused.)
  if (!*width0) *width0 = LoadF(base, w + 12);
  StoreF(base, w + 12, *width0 + shift2 + std::max(0.f, w2 - room) + pad);
  // The cursors' column step (+40 of the structs at w + 288 / 292, 2 columns).
  for (const uint32_t at : {w + 288, w + 292}) {
    const uint32_t cur = PPC_LOAD_U32(at);
    if (cur && PPC_LOAD_U32(cur + 16) == 2) {
      if (!*step0) *step0 = LoadF(base, cur + 40);
      StoreF(base, cur + 40, *step0 + shift2);
    }
  }
  list_fields.clear();
}

// The scroll list of the menu and Status page 2: 3 kanji a name, no costs.
PPC_FUNC_IMPL(__imp__sub_8219E430);
PPC_FUNC(sub_8219E430) {
  static float width0 = 0, step0 = 0;
  list_fields.clear();
  __imp__sub_8219E430(ctx, base);
  SpreadList(base, 0, 4, 3, false, &width0, &step0);
}

// The battle menus: its scroll list (lr 821D6EF4 names at 1 and 7, 821D6F44
// TP costs at 4 and 10) had "Young 5rass", "Water 10ragon".
PPC_FUNC_IMPL(__imp__sub_821D49B0);
PPC_FUNC(sub_821D49B0) {
  static float width0 = 0, step0 = 0;
  list_fields.clear();
  __imp__sub_821D49B0(ctx, base);
  SpreadList(base, 1, 7, 4, true, &width0, &step0);
}

// Colours count cells of window r3 from (r4 column, r5 row), e.g. the gold of
// equipped items in the item list (10 cells), the grey of unpicked Orders
// options. An English field: its own cells, where the layout hook laid it
// (an option asked inside the longer label before it greyed the label's
// tail). Else twice as many (English takes up to twice the cells, see
// WideCols), to the row's end at most.
PPC_FUNC_IMPL(__imp__sub_822BEA10);
PPC_FUNC(sub_822BEA10) {
  const uint32_t w = ctx.r3.u32;
  const int cols = PPC_LOAD_U32(w + 276);
  int col = ctx.r4.s32, n = ctx.r6.s32;
  if (MapColour(w, ctx.r5.s32, &col, &n)) {
    // The option's field may have been laid further right, past the English
    // before it (the battle item list's right column after a long name).
    col = MovedCol(base, w, col, ctx.r5.s32);
    n = std::min(n, cols - col);
  } else if (!SpacedRun(base, w, &col, ctx.r5.s32, &n) && n > 0 && cols - col > n) {
    n = std::min(n * 2, cols - col);
  }
  ctx.r4.u64 = col;
  ctx.r6.u64 = n;
  CellLog(base, w, ctx.r5.s32, "A10", ctx.r4.s32, ctx.r6.s32, uint32_t(ctx.lr));
  __imp__sub_822BEA10(ctx, base);
}

// ZIRIA_MAP_LOG=1: map loads (map file names map%03d_%03d.*), to find the
// numbers a warp needs.
#define MAP_LOG_HOOK(fn)                                                    \
  PPC_FUNC_IMPL(__imp__##fn);                                               \
  PPC_FUNC(fn) {                                                            \
    static const bool log = getenv("ZIRIA_MAP_LOG");                        \
    if (log) {                                                              \
      fprintf(stderr, "recomp: " #fn " r3 %08x r4 %d r5 %d r6 %d lr %08x\n", \
              ctx.r3.u32, ctx.r4.s32, ctx.r5.s32, ctx.r6.s32,               \
              uint32_t(ctx.lr));                                            \
    }                                                                       \
    __imp__##fn(ctx, base);                                                 \
  }

MAP_LOG_HOOK(sub_8215B1C8)
// Loads map (r4, sub-map r5) into the world r3. The frame loop calls it from
// 0x82156490 with the map a transition asked for (world +3124/+3128).
// ZIRIA_WARP=map,sub[,from_map,from_sub] (numbers from Data_2/map.hed:
// Tsuchiura 21,0; its item shop 21,104; the Tsukuba field 0,0) replaces the
// first transition after the save's own map, e.g. walking out of the inn, for
// testing screens without playing there. The map's script places the player
// by the map they came from (+3132/+3136); a building (sub >= 100) is entered
// from its town by default.
PPC_FUNC_IMPL(__imp__sub_8215BF98);
PPC_FUNC(sub_8215BF98) {
  static const bool log = getenv("ZIRIA_MAP_LOG");
  static int warp_map = -1, warp_sub = 0, from_map = -1, from_sub = 0,
             transitions = 0;
  static const bool warp = [] {
    const char* w = getenv("ZIRIA_WARP");
    const int n = w ? sscanf(w, "%d,%d,%d,%d", &warp_map, &warp_sub, &from_map,
                             &from_sub)
                    : 0;
    if (n == 2 && warp_sub >= 100) {  // a building: enter it from its town
      from_map = warp_map;
      from_sub = 0;
    }
    return n >= 2;
  }();
  // ZIRIA_WARP_AT=3: swap the third load instead (walk out of the inn and
  // back in), so a building is entered by its door, as from its town.
  static const int warp_at = getenv("ZIRIA_WARP_AT") ? atoi(getenv("ZIRIA_WARP_AT")) : 2;
  if (warp && uint32_t(ctx.lr) == 0x82156490 && ctx.r4.s32 >= 0 &&
      ++transitions == warp_at) {  // 1: the save's own map; 2: the first exit
    fprintf(stderr, "recomp: warp %d,%d -> %d,%d\n", ctx.r4.s32, ctx.r5.s32,
            warp_map, warp_sub);
    ctx.r4.u64 = warp_map;
    ctx.r5.u64 = warp_sub;
    PPC_STORE_U32(ctx.r3.u32 + 3124, warp_map);
    PPC_STORE_U32(ctx.r3.u32 + 3128, warp_sub);
    if (from_map >= 0) {  // where the player came from: the map's script
      PPC_STORE_U32(ctx.r3.u32 + 3112, from_map);  // places them by it
      PPC_STORE_U32(ctx.r3.u32 + 3116, from_sub);  // (+3112 current until
      PPC_STORE_U32(ctx.r3.u32 + 3132, from_map);  // the load, +3132
      PPC_STORE_U32(ctx.r3.u32 + 3136, from_sub);  // previous)
    }
  }
  if (log) {
    fprintf(stderr, "recomp: sub_8215BF98 r4 %d r5 %d lr %08x world", ctx.r4.s32,
            ctx.r5.s32, uint32_t(ctx.lr));
    for (int o = 3080; o < 3200; o += 4) {
      fprintf(stderr, " %d:%d", o, int32_t(PPC_LOAD_U32(ctx.r3.u32 + o)));
    }
    fprintf(stderr, "\n");
  }
  __imp__sub_8215BF98(ctx, base);
}
MAP_LOG_HOOK(sub_8215B4F8)

// Re-places count cells of window r3 from (r4, r5) (a larger title, centred
// for its Japanese length): x on the grid again. Cover the whole English run,
// put the proportional spacing back at the new scale and centre it again.
PPC_FUNC_IMPL(__imp__sub_822BEC48);
PPC_FUNC(sub_822BEC48) {
  const uint32_t w = ctx.r3.u32;
  const int row = ctx.r5.s32, col = MovedCol(base, w, ctx.r4.s32, row);
  ctx.r4.u64 = col;
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  const uint32_t recs = PPC_LOAD_U32(w + 284);
  int n = ctx.r6.s32;
  const bool ok = col >= 0 && row >= 0 && row < rows && n >= 2 &&
                  col + n <= cols &&
                  spaced_x.count(recs + (row * cols + col) * 52);
  if (ok) {
    while (col + n < cols &&
           spaced_x.count(recs + (row * cols + col + n) * 52)) {
      n++;
    }
    ctx.r6.u64 = n;
  }
  const int asked = ok ? n : 0;
  CellLog(base, w, row, ok ? "C48" : "C48-skip", col, ctx.r6.s32, uint32_t(ctx.lr));
  __imp__sub_822BEC48(ctx, base);
  DumpRow(base, w, row, "C48-after");
  if (!ok) return;
  const uint32_t first = recs + (row * cols + col) * 52;
  const float s0 = spaced_x[first];
  const float x0 = LoadF(base, first);
  const float step = LoadF(base, first + 52) - x0;  // cells per column now
  if (step <= 0) return;
  const float s_last = spaced_x[first + (asked - 1) * 52];
  // The game centred asked cells of step each; the English is narrower.
  const float shift = (asked * step - (s_last - s0 + 1) * step) / 2;
  const uint32_t y = PPC_LOAD_U32(first + 4);
  for (int k = 0; k < asked; k++) {
    StoreF(base, first + k * 52,
           x0 + shift + (spaced_x[first + k * 52] - s0) * step);
    PPC_STORE_U32(first + k * 52 + 4, y);  // cells past the game's run too
  }
}

// Re-places r8 cells of window r3 from (r4, r5) at pixel positions: x f1,
// y f2, one step f3 apart (or each cell's size at +32; the float at
// 0x8204760C means "unset"). The status screen's equipment names (a {0231}
// variable) and shop lists go through it: a grid again, cut at the Japanese
// length. Cover the whole English run and put the proportional spacing back.
PPC_FUNC_IMPL(__imp__sub_822BE6C8);
PPC_FUNC(sub_822BE6C8) {
  if (uint32_t(ctx.lr) == 0x821A03C8u || uint32_t(ctx.lr) == 0x821A03FCu) {
    if (MapLabelCell(ctx, base)) __imp__sub_822BE6C8(ctx, base);
    return;
  }
  const uint32_t w = ctx.r3.u32;
  // The save lists' "12段" under each face: its 3 cells placed one a call
  // (r27 + r28, r28 0..2; the last at lr 8225C8BC). "Lv 12" is 5 cells and
  // the next face's field was moved past it: the first call places the whole
  // English field, the other two would move cells of the wrong field
  // ("Lv    5L4").
  if (uint32_t(ctx.lr) == 0x8225C874u || uint32_t(ctx.lr) == 0x8225C8BCu) {
    const int k = uint32_t(ctx.lr) == 0x8225C8BCu ? 2 : ctx.r28.s32;
    const int at = MovedCol(base, w, ctx.r4.s32 - k, ctx.r5.s32);
    if (k > 0 && k <= 2 && field_end.count(Rec(base, w, at, ctx.r5.s32))) return;
  }
  const int row = ctx.r5.s32, col = MovedCol(base, w, ctx.r4.s32, row);
  ctx.r4.u64 = col;
  const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
  const uint32_t recs = PPC_LOAD_U32(w + 284);
  // Still as the layout hook spaced it (a stale entry from older text fails).
  auto spaced = [&](int c) {
    const uint32_t r = recs + (row * cols + c) * 52;
    auto it = spaced_x.find(r);
    return it != spaced_x.end() && !(PPC_LOAD_U32(r + 48) & 2) &&
           LoadF(base, r) == it->second;
  };
  int n = ctx.r8.s32;
  const bool ok = col >= 0 && row >= 0 && row < rows && n >= 1 &&
                  col + n <= cols && spaced(col);
  if (ok) {
    while (col + n < cols && spaced(col + n)) n++;
    if (field_end.count(recs + (row * cols + col) * 52)) {
      // Its own cells: to the end of the fields that start in the cells asked
      // (Status lays "Wpn" at col 0, the name at col 3 and asks for 15: a
      // 15-letter name left its last 3 letters on the grid).
      int e = col + ctx.r8.s32;
      for (int c = col; c < col + ctx.r8.s32; c++) {
        if (auto f = field_end.find(recs + (row * cols + c) * 52); f != field_end.end()) {
          e = std::max(e, f->second);
        }
      }
      n = std::min(n, e - col);
    }
    ctx.r8.u64 = n;
  }
  CellLog(base, w, row, "6C8", col, n, uint32_t(ctx.lr));
  const float unset = LoadF(base, 0x8204760Cu);
  const float step_arg = float(ctx.f3.f64);
  __imp__sub_822BE6C8(ctx, base);
  if (!ok) return;
  const uint32_t first = recs + (row * cols + col) * 52;
  const float step = step_arg != unset ? step_arg : LoadF(base, first + 32);
  if (!(step > 0)) return;
  // The run is placed from its grid column, so rows whose first letter the
  // layout hook indented differently (Status: "Wpn", " Hd") keep their names
  // in one column. A moved field's first cell is drawn far from its column:
  // from that cell then.
  const float first_x = spaced_x[first];
  const bool from_col = std::fabs(first_x - col) < 1.5f;
  const float s0 = from_col ? float(col) : first_x, x0 = LoadF(base, first);
  for (int k = from_col ? 0 : 1; k < n; k++) {
    const uint32_t r = first + k * 52;
    StoreF(base, r, x0 + (spaced_x[r] - s0) * step);
  }
}

// Offsets r8 cells of window r3 from (r4, r5) by f1, f2 px (+8, +12; the
// float at 0x8204760C leaves one as is): the scroll title's "（戦闘時）", 6 cells. English laid by the hook runs past the
// Japanese length ("(Battl e)"): cover the whole spaced run.
PPC_FUNC_IMPL(__imp__sub_822BE968);
PPC_FUNC(sub_822BE968) {
  const uint32_t w = ctx.r3.u32;
  int col = ctx.r4.s32, n = ctx.r8.s32;
  const int row = ctx.r5.s32;
  if (SpacedRun(base, w, &col, row, &n)) {
    if (ctx.r8.s32 == 1) {
      // One cell at a time: the shop list packs a price's digits (x - 12 px
      // a cell), which the English spacing has done already. Keep x.
      ctx.f1.f64 = LoadF(base, 0x8204760Cu);
      n = 1;
    }
  } else if (n > 1) {
    // A run already re-placed in pixels (a tutorial title, sub_822BEC48)
    // isn't "spaced" any more: cover the English field all the same, or the
    // title's tail past the game's 25 cells stays behind as the rest moves.
    const int cols = PPC_LOAD_U32(w + 276), rows = PPC_LOAD_U32(w + 280);
    if (col >= 0 && col < cols && row >= 0 && row < rows) {
      auto f = field_end.find(Rec(base, w, col, row));
      if (f != field_end.end() && f->second > col + n) n = std::min(f->second, cols) - col;
    }
  }
  ctx.r4.u64 = col;
  ctx.r8.u64 = n;
  CellLog(base, w, row, "968", col, n, uint32_t(ctx.lr));
  __imp__sub_822BE968(ctx, base);
}

// Places r8 cells of window r3 from (r4, r5) at pixels, offset f1/f2, in
// colour r10: the Arts list, 6 cells a name. "Flame Toad" left "Toad" on the
// grid, away from "Flame": cover the whole spaced run.
PPC_FUNC_IMPL(__imp__sub_822BE820);
PPC_FUNC(sub_822BE820) {
  int col = ctx.r4.s32, n = ctx.r8.s32;
  // The shop's carrier rows (sub at 821C0000: name at col 1, "空き12" at col
  // 5): 9 cells styled from col 1, then the last digit (col 8) pulled in.
  // "Free" is laid after an English name, past those 9 cells: the first call
  // covers it to its end, the second would pull a letter ("Fre  23").
  const uint32_t lr = uint32_t(ctx.lr);
  if (lr == 0x821C00B8u || lr == 0x821C00DCu) {
    const uint32_t w = ctx.r3.u32;
    const int free_col = MovedCol(base, w, 5, ctx.r5.s32);
    auto f = field_end.find(Rec(base, w, free_col, ctx.r5.s32));
    if (f != field_end.end()) {
      if (lr == 0x821C00DCu) return;
      n = std::max(n, f->second - col);
    }
  }
  SpacedRun(base, ctx.r3.u32, &col, ctx.r5.s32, &n);
  ctx.r4.u64 = col;
  ctx.r8.u64 = n;
  CellLog(base, ctx.r3.u32, ctx.r5.s32, "820", col, n, uint32_t(ctx.lr));
  __imp__sub_822BE820(ctx, base);
}

// Clears a block of cells of window r3 from (r4 column, r5 row), r6 wide,
// r7 high (a tutorial page before the next). English used up to twice the
// cells of the Japanese, so clear twice as wide, to the row's end at most.
PPC_FUNC_IMPL(__imp__sub_822BE518);
PPC_FUNC(sub_822BE518) {
  const int cols = PPC_LOAD_U32(ctx.r3.u32 + 276);
  if (ctx.r7.s32 == 1) {  // one row: a field, maybe moved past English
    ctx.r4.u64 = MovedCol(base, ctx.r3.u32, ctx.r4.s32, ctx.r5.s32);
  }
  CellLog(base, ctx.r3.u32, ctx.r5.s32, "518", ctx.r4.s32, ctx.r6.s32, uint32_t(ctx.lr));
  const int room = cols - ctx.r4.s32;
  if (ctx.r6.s32 > 0 && room > ctx.r6.s32) {
    int n = std::min(ctx.r6.s32 * 2, room);
    // Not into another English field that starts in the extra cells (the
    // Equip screen clears 10 stat cells at col 0: the equipment row at col 12
    // lost its first 8 letters).
    const int rows = PPC_LOAD_U32(ctx.r3.u32 + 280);
    for (int r = std::max(0, ctx.r5.s32); r < std::min(rows, ctx.r5.s32 + ctx.r7.s32); r++) {
      for (int c = ctx.r4.s32 + ctx.r6.s32; c < ctx.r4.s32 + n; c++) {
        if (field_end.count(Rec(base, ctx.r3.u32, c, r))) n = c - ctx.r4.s32;
      }
    }
    ctx.r6.u64 = n;
  }
  __imp__sub_822BE518(ctx, base);
}

// Redrawn textures (English menu graphics): game:\ziria_tex.bin, "ZTX2"
// (tools/texpack.py). An entry matches a loaded texture of the same size whose
// visible blocks (a bit mask; the padding holds leftover memory) hash to the
// entry's XXH64; the redrawn data then replaces the guest data before the
// texture cache loads it.
#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"

namespace xe::gpu {
extern bool (*texture_replace_hook)(uint32_t address, uint8_t* data,
                                    uint32_t size);
}  // namespace xe::gpu

namespace {

struct TexEntry {
  uint64_t hash;
  uint32_t size, data, mask, block;
};

struct TexPack {
  std::unique_ptr<xe::MappedMemory> map;
  std::vector<TexEntry> entries;
};

TexPack* LoadTexPack() {
  auto* pack = new TexPack();
  pack->map = OpenPatchFile("ziria_tex.bin");
  if (!pack->map) return pack;
  const uint8_t* d = pack->map ? pack->map->data() : nullptr;
  const size_t total = pack->map ? pack->map->size() : 0;
  uint32_t count = 0;
  if (!d || total < 8 || memcmp(d, "ZTX2", 4) ||
      (memcpy(&count, d + 4, 4), 8 + uint64_t(count) * 24 > total)) {
    fprintf(stderr, "recomp: ziria_tex.bin: not a texture pack, ignored\n");
    return pack;
  }
  for (uint32_t i = 0; i < count; i++) {
    TexEntry e;
    memcpy(&e.hash, d + 8 + i * 24, 8);
    memcpy(&e.size, d + 16 + i * 24, 4);
    memcpy(&e.data, d + 20 + i * 24, 4);
    memcpy(&e.mask, d + 24 + i * 24, 4);
    memcpy(&e.block, d + 28 + i * 24, 4);
    if (e.block && uint64_t(e.data) + e.size <= total &&
        uint64_t(e.mask) + (e.size / e.block + 7) / 8 <= total) {
      pack->entries.push_back(e);
    }
  }
  fprintf(stderr, "recomp: ziria_tex.bin: %u textures\n", count);
  return pack;
}

// Returns whether it rewrote the guest data.
bool ReplaceTexture(uint32_t address, uint8_t* data, uint32_t size) {
  static TexPack* pack = LoadTexPack();
  static const bool log = getenv("ZIRIA_TEX_LOG");
  // Entries sharing a mask (the 103 maps) share the hash: one pass per mask.
  std::unordered_map<uint64_t, uint64_t> hashed;
  for (const TexEntry& e : pack->entries) {
    if (e.size != size) continue;
    const uint64_t key = uint64_t(e.mask) << 32 | e.block;
    auto h = hashed.find(key);
    if (h == hashed.end()) {
      const uint8_t* mask = pack->map->data() + e.mask;
      XXH64_state_t st;
      XXH64_reset(&st, 0);
      for (uint32_t i = 0; i < size / e.block; i++) {
        if (mask[i >> 3] >> (i & 7) & 1) {
          XXH64_update(&st, data + i * e.block, e.block);
        }
      }
      h = hashed.emplace(key, XXH64_digest(&st)).first;
    }
    const uint64_t hash = h->second;
    if (log) {
      fprintf(stderr, "recomp: texture %08x size %u visible hash %016llx\n",
              address, size, (unsigned long long)hash);
    }
    if (hash != e.hash) continue;
    memcpy(data, pack->map->data() + e.data, size);
    fprintf(stderr, "recomp: texture %08x replaced\n", address);
    return true;
  }
  return false;
}

struct TexHookInit {
  TexHookInit() { xe::gpu::texture_replace_hook = &ReplaceTexture; }
} tex_hook_init;

}  // namespace

// D3D's GPU watchdog (r3 = {device, last progress time in ms, last ring read
// pointer}): when the read pointer hasn't moved for 2000 ms it flags the
// device as hung (flags at +10433 |= 6) and nothing is drawn again: the game
// freezes with the scene still presented. The emulated GPU can't hang, but on
// a slow host one stall can last longer (seen on Intel UHD at a battle's
// start and after an enemy's death). Restart its timer on every check.
PPC_FUNC_IMPL(__imp__sub_822DEFF8);
PPC_FUNC(sub_822DEFF8) {
  const uint32_t now = PPC_LOAD_U32(PPC_LOAD_U32(ctx.r13.u32 + 256) + 88);
  PPC_STORE_U32(ctx.r3.u32 + 4, now);
  static uint32_t last_print = 0;  // diagnostic: a wait that lasts over 3 s
  static uint32_t wait_start = 0, last_call = 0;
  if (now - last_call > 100) wait_start = now;
  last_call = now;
  if (now - wait_start > 3000 && now - last_print > 2000) {
    last_print = now;
    const uint32_t dev = PPC_LOAD_U32(ctx.r3.u32);
    const uint32_t rp = PPC_LOAD_U32(dev + 10384);
    fprintf(stderr, "recomp: gpu wait %u ms dev %08x target %08x read[%08x] %08x write %08x seen %08x flags %02x f13536 %08x lr %08x\n",
            now - wait_start, dev, ctx.r30.u32, rp, PPC_LOAD_U32(rp), PPC_LOAD_U32(dev + 10396),
            PPC_LOAD_U32(ctx.r3.u32 + 8), PPC_LOAD_U8(dev + 10433), PPC_LOAD_U32(dev + 13536), ctx.lr);
  }
  __imp__sub_822DEFF8(ctx, base);
}

// Per-frame walk of the task table (512 x 428 bytes at 0x82B352B8). The engine
// only advances an actor's animation while its scene box is in view, and on
// Batocera (Intel UHD) that box was found left empty (min = FLT_MAX) after an
// animation change: the animation never ran and the battle waited on it
// forever. Give an empty box back the model's own box (model+252).
// shortcut: covers models owned by a task (task+20), which is where the stall
// was seen; who empties the box is not known, fix that instead if found.
PPC_FUNC_IMPL(__imp__sub_82183468);
PPC_FUNC(sub_82183468) {
  for (uint32_t t = 0x82B352B8; t < 0x82B352B8 + 512 * 428; t += 428) {
    const uint32_t model = PPC_LOAD_U32(t + 20);
    if (!PPC_LOAD_U32(t) || model < 0x82000000 || model >= 0x83000000) continue;
    const uint32_t actor = PPC_LOAD_U32(model + 276);
    const uint32_t box = actor ? PPC_LOAD_U32(actor + 12) : 0;
    if (!box || PPC_LOAD_U32(box) != 0x82112990 ||
        PPC_LOAD_U32(box + 8) != 0x7F7FFFFF ||
        PPC_LOAD_U32(model + 252) == 0x7F7FFFFF) continue;
    for (uint32_t i = 0; i < 24; i += 4)
      PPC_STORE_U32(box + 8 + i, PPC_LOAD_U32(model + 252 + i));
    if (getenv("ZIRIA_BOX_LOG"))
      fprintf(stderr, "recomp: empty box restored, model %08x\n", model);
  }
  __imp__sub_82183468(ctx, base);
}

// Glyph code -> font index. ZIRIA_DRAW_LOG: each distinct caller once.
PPC_FUNC_IMPL(__imp__sub_822BE040);
PPC_FUNC(sub_822BE040) {
  if (draw_log) {
    static std::unordered_set<uint32_t> seen;
    if (seen.insert(uint32_t(ctx.lr)).second) {
      fprintf(stderr, "recomp: glyph lookup from %08x code %04x\n",
              uint32_t(ctx.lr), ctx.r3.u32 & 0xffff);
    }
  }
  __imp__sub_822BE040(ctx, base);
}

// Measures a message (r3) for a window: r4 <- columns (longest line in
// characters), r5 <- rows. Windows are sized from it (the loading box, some
// confirmations), and English has ~3x the characters of the Japanese in
// narrow letters: give the columns its proportional width instead.
PPC_FUNC_IMPL(__imp__sub_822BF430);
PPC_FUNC(sub_822BF430) {
  XCtx* const x = reinterpret_cast<RecompFrame*>(&ctx)->x;
  uint32_t text = Translate(x, ctx.r3.u32, false);
  if (!text) text = ctx.r3.u32;
  const uint32_t cols_out = ctx.r4.u32;
  __imp__sub_822BF430(ctx, base);
  const uint8_t* p = base + text;
  if (!cols_out || !IsEnglish(p)) return;
  float pen = 0, widest = 0;
  uint16_t code;
  for (int i = 0; i < 4096 && *p; i++) {
    const int t = NextToken(p, &code);
    if (t < 0) break;
    if (t == 0) {
      if (code == 0x0100 || code == 0x0102) pen = 0;
      else if (code >> 8 == 0x04) pen += kCell;  // button icon
      continue;
    }
    float xx, advance;
    Spacing(code, pen, &xx, &advance);
    pen += advance;
    widest = std::max(widest, pen);
  }
  const int cols = int(widest / kCell) + 1;
  if (cols < int(PPC_LOAD_U32(cols_out))) PPC_STORE_U32(cols_out, cols);
}

// Launcher: the app holds no game data. Started without a target, it asks
// once for the player's game (default.xex in the extracted folder, or a disc
// image), checks it is the one this code was recompiled from, remembers it and
// boots it.
namespace xe {
extern std::string (*launch_filter)(const std::filesystem::path& path);
}  // namespace xe
namespace xe::app {
extern std::filesystem::path (*default_target)(
    const std::filesystem::path& storage_root,
    const std::function<std::filesystem::path(const std::string&)>& pick_file,
    const std::function<void(const std::string&)>& tell);
}  // namespace xe::app

namespace {

constexpr uint64_t kXexSize = 7778304, kXexHash = 0x7c6ac059a86edfc7;  // XXH64
constexpr const char* kNotZiria =
    "That is not the Japanese disc of Tengai Makyou Ziria: Haruka naru Jipang "
    "(or its default.xex was modified).";

bool IsZiriaXex(const xe::MappedMemory* map) {
  return map && map->size() == kXexSize &&
         XXH64(map->data(), map->size(), 0) == kXexHash;
}

// Empty if the target (a folder's default.xex, or a disc image) is the game,
// else what is wrong with it.
std::string CheckGame(const std::filesystem::path& target) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(target, ec)) {
    return "The game can't be found at " + xe::path_to_utf8(target) + ".";
  }
  std::string name = xe::path_to_utf8(target.filename());
  std::transform(name.begin(), name.end(), name.begin(), ::tolower);
  const char* parts[] = {"Data/data0.afs", "Data_2/map.hed", "Data_3"};
  if (name == "default.xex") {
    auto map = xe::MappedMemory::Open(target, xe::MappedMemory::Mode::kRead);
    if (!IsZiriaXex(map.get())) return kNotZiria;
    for (const char* f : parts) {
      if (!std::filesystem::exists(target.parent_path() / f, ec)) {
        return std::string("The game folder is missing ") + f +
               ": copy the whole disc.";
      }
    }
    return {};
  }
  xe::vfs::DiscImageDevice disc("", target);
  if (!disc.Initialize()) {
    return "Choose the default.xex in your game folder, or a disc image (.iso).";
  }
  auto* xex = disc.ResolvePath("default.xex");
  auto map = xex ? xex->OpenMapped(xe::MappedMemory::Mode::kRead) : nullptr;
  if (!IsZiriaXex(map.get())) return kNotZiria;
  for (const char* f : parts) {
    std::string inside(f);
    std::replace(inside.begin(), inside.end(), '/', '\\');
    if (!disc.ResolvePath(inside)) {
      return std::string("The disc image is missing ") + f + ".";
    }
  }
  return {};
}

std::filesystem::path LauncherTarget(
    const std::filesystem::path& storage_root,
    const std::function<std::filesystem::path(const std::string&)>& pick_file,
    const std::function<void(const std::string&)>& tell) {
  const auto saved = storage_root / "ziria_game.txt";
  std::filesystem::path game;
  {
    std::ifstream in(saved);
    std::string line;
    if (std::getline(in, line)) game = xe::to_path(line);
  }
  if (!game.empty() && CheckGame(game).empty()) return game;
  if (!game.empty()) {
    tell("The game chosen before (" + xe::path_to_utf8(game) +
         ") can't be used any more. Please choose it again.");
  }
  for (;;) {
    game = pick_file(
        "Choose Tengai Makyou Ziria: the default.xex in your game folder, or "
        "your disc image (.iso)");
    if (game.empty()) return {};
    const std::string problem = CheckGame(game);
    if (problem.empty()) break;
    tell(problem);
  }
  std::error_code ec;
  std::filesystem::create_directories(storage_root, ec);
  std::ofstream(saved) << xe::path_to_utf8(game) << "\n";
  return game;
}

// Every launch (File > Open, the game list, a dropped file): this game only.
// The recompiled code fits no other title.
std::string LaunchFilter(const std::filesystem::path& path) {
  if (CheckGame(path).empty()) return {};
  return "This app only runs Tengai Makyou Ziria: Haruka naru Jipang (the "
         "default.xex in its folder, or its disc image).";
}

struct LauncherInit {
  LauncherInit() {
    xe::app::default_target = &LauncherTarget;
    xe::launch_filter = &LaunchFilter;
  }
} launcher_init;

}  // namespace

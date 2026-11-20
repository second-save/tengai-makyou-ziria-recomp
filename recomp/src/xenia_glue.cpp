// Plugs the recompiled game code into XeniOS: game functions run as compiled
// C++, everything else (kernel imports, kernel trampolines) stays with Xenia.
// Design notes: NOTES.md, "Runtime on XeniOS".
#include <cstdio>
#include <cstdlib>
#include <mach-o/dyld.h>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <unordered_set>

#include "xenia/base/clock.h"
#include "xenia/base/logging.h"
#include "xenia/base/mapped_memory.h"
#include "xenia/cpu/backend/backend.h"
#include "xenia/cpu/function.h"
#include "xenia/cpu/processor.h"
#include "xenia/cpu/thread_state.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/memory.h"
#include "xenia/vfs/virtual_file_system.h"

#include "ppc_recomp_shared.h"
#include "xenia_overrides.h"

using XCtx = xe::cpu::ppc::PPCContext;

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

struct Init {
  Init() {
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
    fprintf(stderr, "recomp: image slide 0x%lx\n",
            long(_dyld_get_image_vmaddr_slide(0)));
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

// Movie player (index, skip button mask, pad source, name). The story movies
// pass no skip mask; give them START so a long cutscene can be skipped.
PPC_FUNC_IMPL(__imp__sub_821687F8);
PPC_FUNC(sub_821687F8) {
  if (!ctx.r4.u32) {
    ctx.r4.u64 = 0x0010;  // XINPUT_GAMEPAD_START
  }
  __imp__sub_821687F8(ctx, base);
}

// Translated text. tools/script_text.py builds game:\ziria_en.bin, a table of
// (FNV-1a 64 of the original message, translation). The table is copied into
// guest memory once; the expander below then reads translations from there.
namespace {

// Same rules as measure() in tools/script_text.py; keep the two in step.
int ArgBytes(uint8_t c, uint8_t s) {
  switch (c << 8 | s) {
    case 0x0100: case 0x0101: case 0x0102: return 0;
    case 0x0235: case 0x0236: return 2;
    case 0x0501: case 0x0503: case 0x0504: case 0x0505: case 0x0510: return 4;
    case 0x0600: case 0x0630: return 2;
    case 0x070b: case 0x0710: return 2;
    case 0x070c: return 4;
    case 0x0848: case 0x0850: case 0x0860: case 0x0870: return 2;
    case 0x0863: case 0x0864: return 6;
    case 0x0865: case 0x0866: return 8;
  }
  return (c == 0x02 || c == 0x03 || c == 0x07 || c == 0x08) ? 0 : -1;
}

// Length of the message at p, terminator included; 0 if it isn't one.
uint32_t MeasureMessage(const uint8_t* p, uint32_t limit) {
  uint32_t i = 0;
  while (i + 1 < limit) {
    const uint8_t c = p[i], s = p[i + 1];
    if (c == 0) {
      return s == 0 ? i + 2 : 0;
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

uint64_t Fnv64(const uint8_t* p, uint32_t n) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 0x100000001b3ull;
  }
  return h;
}

// key -> guest address of the translation.
using TextTable = std::unordered_map<uint64_t, uint32_t>;

TextTable* LoadTextTable(XCtx* x) {
  auto* table = new TextTable();
  auto* entry =
      x->kernel_state->file_system()->ResolvePath("game:\\ziria_en.bin");
  if (!entry) {
    return table;
  }
  auto map = entry->OpenMapped(xe::MappedMemory::Mode::kRead);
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
  return table;
}

}  // namespace

// The text expander (message, buffer, ...): copies a message into its
// buffer, expanding names and numbers. Every message the scripts show passes
// through it, so a translation goes in by changing the message pointer.
// ZIRIA_TEXT_LOG=1 prints each message's key, to find a line seen on screen.
PPC_FUNC_IMPL(__imp__sub_822BFF88);
PPC_FUNC(sub_822BFF88) {
  static TextTable* table =
      LoadTextTable(reinterpret_cast<RecompFrame*>(&ctx)->x);
  static const bool log = getenv("ZIRIA_TEXT_LOG");
  if (!table->empty() || log) {
    const uint8_t* p = base + ctx.r3.u32;
    if (const uint32_t n = MeasureMessage(p, 4096)) {
      const uint64_t key = Fnv64(p, n);
      auto it = table->find(key);
      if (log) {
        fprintf(stderr, "recomp: text %016llx %s\n", (unsigned long long)key,
                it == table->end() ? "-" : "translated");
      }
      if (it != table->end()) {
        ctx.r3.u64 = it->second;
      }
    }
  }
  __imp__sub_822BFF88(ctx, base);
}

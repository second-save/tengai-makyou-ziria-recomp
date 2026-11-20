// Plugs the recompiled game code into XeniOS: game functions run as compiled
// C++, everything else (kernel imports, kernel trampolines) stays with Xenia.
// Design notes: NOTES.md, "Runtime on XeniOS".
#include <cstdio>
#include <cstdlib>
#include <mach-o/dyld.h>
#include <memory>
#include <unordered_set>

#include "xenia/base/clock.h"
#include "xenia/base/logging.h"
#include "xenia/cpu/backend/backend.h"
#include "xenia/cpu/function.h"
#include "xenia/cpu/processor.h"
#include "xenia/cpu/thread_state.h"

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

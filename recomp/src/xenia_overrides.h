// Force-included (-include) into every generated file when the recompiled code
// runs on top of XeniOS. Replaces XenonRecomp's default macros; see xenia_glue.cpp.
#pragma once
#include <cstdint>

struct PPCContext;
// Host function per guest code address, index (address - PPC_CODE_BASE) / 4. Null: not ours.
extern void** RecompFuncTable;
extern "C" void RecompPreempt(PPCContext& ctx);
// Calls a guest address through Xenia (kernel import or code we did not recompile).
extern "C" void RecompCallXenia(PPCContext& ctx, uint32_t address, void** cache);

// mftb must tick at the rate Xenia reports to the game (50 MHz guest clock),
// not at the host counter's rate, or the game's timers run at the wrong speed.
extern "C" uint64_t RecompTimebase();
#define PPC_QUERY_TIMEBASE() RecompTimebase()

// Xenia maps the vE0000000 heap 0x1000 higher on 16K-page hosts (Memory::TranslateVirtual).
// On 4K-page hosts (Linux/macOS x86-64) the file mapping carries that skew and the pointer
// is flat. Windows (64K allocation granularity) always adds it (memory.h, XE_PLATFORM_WIN32).
#if defined(__x86_64__) && !defined(_WIN32)
#define PPC_HOST_PTR(x) (base + (x))
#else
#define PPC_HOST_PTR(x) (base + (x) + ((uint32_t)(x) >= 0xE0000000u ? 0x1000 : 0))
#endif

#if defined(__x86_64__)
// GPU registers (0x7FC8xxxx) fault and Xenia's x86 MMIO handler emulates the
// access, but it decodes only plain mov/movbe. Clang folds even volatile loads
// into ALU ops (orl 0x7fc83c00(%rbx),%edi), so 32-bit accesses go through a mov.
static inline uint32_t RecompLoad32(const void* p) {
  uint32_t v;
  __asm__ volatile("movl %1, %0" : "=r"(v) : "m"(*(const uint32_t*)p));
  return v;
}
static inline void RecompStore32(void* p, uint32_t v) {
  __asm__ volatile("movl %1, %0" : "=m"(*(uint32_t*)p) : "r"(v));
}
#define PPC_LOAD_U32(x) __builtin_bswap32(RecompLoad32(PPC_HOST_PTR(x)))
#define PPC_STORE_U32(x, y) RecompStore32(PPC_HOST_PTR(x), __builtin_bswap32(y))
#endif

// Xenia threads are cooperative fibers: poll the preempt flag, whose address
// the glue keeps right after the context (RecompFrame in xenia_glue.cpp).
#define PPC_SAFEPOINT() \
    do { if (__builtin_expect(**(const volatile uint8_t**)((char*)&ctx + sizeof(PPCContext)), 0)) RecompPreempt(ctx); } while (0)

#define PPC_CALL_INDIRECT_FUNC(x) \
    do { \
        uint32_t target_ = (x); \
        uint64_t offset_ = uint64_t(target_) - PPC_CODE_BASE; \
        PPCFunc* func_ = offset_ < PPC_CODE_SIZE ? (PPCFunc*)RecompFuncTable[offset_ >> 2] : nullptr; \
        if (func_) func_(ctx, base); else RecompCallXenia(ctx, target_, nullptr); \
    } while (0)

#ifdef ZIRIA_BISECT
// Debug build: functions in [RecompJitLo, +RecompJitSpan) run on Xenia's JIT
// instead (env ZIRIA_JIT_RANGE=lo:hi), to bisect a miscompiled function.
#include <cstdlib>
extern uint32_t RecompJitLo, RecompJitSpan;
#define PPC_FUNC_PROLOGUE() \
    do { \
        static const uint32_t addr_ = strtoul(__func__ + 11, nullptr, 16); /* "__imp__sub_XXXXXXXX" */ \
        if (addr_ - RecompJitLo < RecompJitSpan) { RecompCallXenia(ctx, addr_, nullptr); return; } \
    } while (0)
#endif

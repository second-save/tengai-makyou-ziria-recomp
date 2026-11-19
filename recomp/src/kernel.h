#pragma once
#include "ppc_recomp_shared.h"

// Reports the first kernel/xam import the game calls that has no implementation yet, then exits.
[[noreturn]] void UnimplementedImport(const char* name, PPCContext& ctx);

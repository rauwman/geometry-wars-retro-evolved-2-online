#pragma once
// Stands in for the SDK's rex/ppc/recompiled_code.h: the shape of a translated function and of the function table.
#include <rex/platform.h>
#include <rex/types.h>

struct PPCContext;
using PPCFunc = void(PPCContext& ctx, u8* base);

#define REX_FUNC(x) void x([[maybe_unused]] PPCContext& __restrict ctx, [[maybe_unused]] u8* base)
#define REX_EXTERN(x) extern "C" REX_FUNC(x)

struct PPCFuncMapping {
  size_t address;
  PPCFunc* host;
};
extern const PPCFuncMapping kPPCFuncMappings[];

// The SDK may redirect a guest thread it stops only while the thread is in this section.
#define REX_RECOMPILED_CODE_SECTION __attribute__((section("rexguest")))

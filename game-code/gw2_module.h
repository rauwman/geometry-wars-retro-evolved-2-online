#pragma once
// Takes the place of the header the code generator writes for a program that is built with the whole SDK
// (generated/default/*_pch.h): the same macros, but everything outside the game's own code goes through
// GameModuleHost.

#define REX_IMAGE_BASE 0x82000000ull
#define REX_IMAGE_SIZE 0x220000ull
#define REX_CODE_BASE 0x82030000ull
#define REX_CODE_SIZE 0x14A1A4ull
#define REX_FUNCTION_TABLE_BASE 0x82220000ull
#define REX_THUNK_RESERVE_SIZE 0x10000ull
#define REX_SHIM_HEAP 0

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <type_traits>

#include <rex/platform.h>
#include <rex/types.h>
#include <rex/ppc/context.h>
#include <rex/ppc/fpu.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/ppc/vmx.h>

#include "gw2_module_abi.h"

extern "C" __attribute__((visibility("hidden"))) const gw2::GameModuleHost* gw2_host;
extern const rex::ppc::PPCImage kPPCImageConfig;
extern const rex::ppc::PPCCallUsage kPPCCallUsage[];

#define DECLARE_REX_FUNC(name) \
  REX_EXTERN(name);            \
  REX_EXTERN(__imp__##name)

#define DEFINE_REX_FUNC(name)                                \
  __attribute__((alias("__imp__" #name)))                    \
  __attribute__((weak, noinline)) extern "C" REX_FUNC(name); \
  REX_RECOMPILED_CODE_SECTION REX_EXTERN(__imp__##name)

#define REX_FUNC_PROLOGUE() __builtin_assume(((size_t)base & 0x1F) == 0)

#define REX_RAW_ADDR(x) (base + (u32)(x))

#define REX_LOAD_U8(x) (*(volatile u8*)REX_RAW_ADDR(x))
#define REX_LOAD_U16(x) __builtin_bswap16(*(volatile u16*)REX_RAW_ADDR(x))
#define REX_LOAD_U32(x) __builtin_bswap32(*(volatile u32*)REX_RAW_ADDR(x))
#define REX_LOAD_U64(x) __builtin_bswap64(*(volatile u64*)REX_RAW_ADDR(x))

#define REX_STORE_U8(x, y) (*(volatile u8*)REX_RAW_ADDR(x) = (y))
#define REX_STORE_U16(x, y) (*(volatile u16*)REX_RAW_ADDR(x) = __builtin_bswap16(y))
#define REX_STORE_U32(x, y) (*(volatile u32*)REX_RAW_ADDR(x) = __builtin_bswap32(y))
#define REX_STORE_U64(x, y) (*(volatile u64*)REX_RAW_ADDR(x) = __builtin_bswap64(y))

// Every guest stack is ordinary memory, so accesses through r1 need nothing else.
#define REX_STACK_LOAD_U8 REX_LOAD_U8
#define REX_STACK_LOAD_U16 REX_LOAD_U16
#define REX_STACK_LOAD_U32 REX_LOAD_U32
#define REX_STACK_LOAD_U64 REX_LOAD_U64
#define REX_STACK_STORE_U8 REX_STORE_U8
#define REX_STACK_STORE_U16 REX_STORE_U16
#define REX_STACK_STORE_U32 REX_STORE_U32
#define REX_STACK_STORE_U64 REX_STORE_U64

// The registers of the graphics (0x7FC8xxxx) and the sound chip (0x7FEAxxxx).
#define REX_GPU_LOAD32(addr) gw2_host->mmio_load(addr)
#define REX_GPU_STORE32(addr, val) gw2_host->mmio_store((addr), (u32)(val))
#define REX_APU_LOAD32(addr) gw2_host->mmio_load(addr)
#define REX_APU_STORE32(addr, val) gw2_host->mmio_store((addr), (u32)(val))

#define REX_IS_MMIO_ADDR(addr) ((addr) - 0x7FC80000u < 0x10000u || (addr) - 0x7FEA0000u < 0x10000u)

#define REX_MM_STORE_U32(addr, val)                    \
  do {                                                 \
    const u32 mmio_address_ = (addr);                  \
    if (REX_IS_MMIO_ADDR(mmio_address_)) {             \
      gw2_host->mmio_store(mmio_address_, (u32)(val)); \
    } else {                                           \
      REX_STORE_U32(mmio_address_, val);               \
    }                                                  \
  } while (0)

#define REX_MM_LOAD_U32(addr)                                                                               \
  ({                                                                                                        \
    const u32 mmio_address_ = (addr);                                                                       \
    REX_IS_MMIO_ADDR(mmio_address_) ? gw2_host->mmio_load(mmio_address_) : (u32)REX_LOAD_U32(mmio_address_); \
  })

#define REX_CALL_FUNC(x) x(ctx, base)

#define REX_LOOKUP_FUNC(x, y) (*(PPCFunc**)(x + REX_FUNCTION_TABLE_BASE + (u64(u32(y) - REX_CODE_BASE) * 2)))

#define REX_RESOLVE_INDIRECT_FUNC(x)                                                        \
  const u32 target_ = (u32)(x);                                                             \
  PPCFunc* function_ = nullptr;                                                             \
  if ((u32)(target_ - REX_CODE_BASE) < REX_CODE_SIZE + REX_THUNK_RESERVE_SIZE) [[likely]] { \
    function_ = REX_LOOKUP_FUNC(base, target_);                                             \
  }                                                                                         \
  if (!function_) [[unlikely]] {                                                            \
    ctx.last_indirect_target = target_;                                                     \
    function_ = gw2_host->resolve_indirect(target_);                                        \
  }

#define REX_CALL_INDIRECT_FUNC(x) \
  do {                            \
    REX_RESOLVE_INDIRECT_FUNC(x)  \
    function_(ctx, base);         \
  } while (0)

#define REX_TAIL_INDIRECT_FUNC(x)                \
  do {                                           \
    REX_RESOLVE_INDIRECT_FUNC(x)                 \
    REX_MUSTTAIL return function_(ctx, base);    \
  } while (0)

#define REX_SET_FLUSH_MODE(enable) \
  do { if (enable) ctx.fpscr.EnableFlushMode(); else ctx.fpscr.DisableFlushMode(); } while (0)

#define REX_UNIMPLEMENTED(addr, opcode) gw2_host->unimplemented(opcode)
#define REX_QUERY_TIMEBASE() gw2_host->timebase()

// Interrupts are on while bit 0x8000 of the machine state register is set. There is no lock behind this.
#define REX_CHECK_GLOBAL_LOCK() ((u64)ctx.msr)
#define REX_ENTER_GLOBAL_LOCK() (ctx.msr &= ~0x8000u)
#define REX_LEAVE_GLOBAL_LOCK() ((void)0)

// The host reads the generated code's section from the module file, or from the names the linker gives its ends.
#define REX_RECOMPILED_CODE() ((const void*)nullptr)

#define ppc_trap(ctx, base, type) gw2_host->trap(ctx, base, type)

// gw2_jump.S. Like the C functions, without the stack unwinding the Windows version of longjmp does.
extern "C" __attribute__((returns_twice)) int gw2_setjmp(void* slot);
extern "C" [[noreturn]] void gw2_longjmp(void* slot, int value);

#define ppc_setjmp(guest_buffer) gw2_setjmp(gw2_host->jump_slot(guest_buffer))

[[noreturn]] inline void ppc_longjmp(u32 guest_buffer, int value) {
  gw2_longjmp(gw2_host->jump_slot(guest_buffer), value);
}

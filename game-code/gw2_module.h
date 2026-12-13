#pragma once
// Takes the place of the header the code generator writes for a program that is built with the whole SDK
// (generated/default/*_pch.h): the same macros, but everything outside the game's own code goes through
// GameModuleHost.

#define REX_IMAGE_BASE 0x82000000ull
#define REX_IMAGE_SIZE 0x220000ull
#define REX_CODE_BASE 0x82030000ull
#define REX_CODE_SIZE 0x14A1A4ull
#define REX_THUNK_RESERVE_SIZE 0x10000ull
#define REXCRT_HEAP 0

#include <rex/types.h>
#include <rex/image_info.h>
#include <rex/ppc/context.h>
#include <rex/ppc/intrinsics.h>

#include "gw2_module_abi.h"

extern "C" __attribute__((visibility("hidden"))) const gw2::GameModuleHost* gw2_host;
extern const rex::PPCImageInfo PPCImageConfig;

#define DECLARE_REX_FUNC(name) \
  REX_EXTERN(name);            \
  REX_EXTERN(__imp__##name)

#define DEFINE_REX_FUNC(name)                                \
  __attribute__((alias("__imp__" #name)))                    \
  __attribute__((weak, noinline)) extern "C" REX_FUNC(name); \
  REX_EXTERN(__imp__##name)

#define REX_FUNC_PROLOGUE() __builtin_assume(((size_t)base & 0x1F) == 0)

#if defined(_WIN32)
#define REX_PHYS_HOST_OFFSET(addr) (((u32)(addr) >= 0xE0000000u) ? 0x1000u : 0u)
#else
#define REX_PHYS_HOST_OFFSET(addr) 0u
#endif

#define REX_RAW_ADDR(x) (base + (u32)(x) + REX_PHYS_HOST_OFFSET(x))

#define REX_LOAD_U8(x) (*(volatile u8*)REX_RAW_ADDR(x))
#define REX_LOAD_U16(x) __builtin_bswap16(*(volatile u16*)REX_RAW_ADDR(x))
#define REX_LOAD_U32(x) __builtin_bswap32(*(volatile u32*)REX_RAW_ADDR(x))
#define REX_LOAD_U64(x) __builtin_bswap64(*(volatile u64*)REX_RAW_ADDR(x))

#define REX_STORE_U8(x, y) (*(volatile u8*)REX_RAW_ADDR(x) = (y))
#define REX_STORE_U16(x, y) (*(volatile u16*)REX_RAW_ADDR(x) = __builtin_bswap16(y))
#define REX_STORE_U32(x, y) (*(volatile u32*)REX_RAW_ADDR(x) = __builtin_bswap32(y))
#define REX_STORE_U64(x, y) (*(volatile u64*)REX_RAW_ADDR(x) = __builtin_bswap64(y))

#define REX_IS_MMIO_ADDR(addr) ((addr) >= 0x7F000000u && (addr) < 0x80000000u)

#define REX_MM_STORE_U32(addr, val)                        \
  do {                                                     \
    u32 mmio_address_ = (addr);                            \
    if (REX_IS_MMIO_ADDR(mmio_address_)) {                 \
      gw2_host->mmio_store(mmio_address_, (u32)(val));     \
    } else {                                               \
      REX_STORE_U32(mmio_address_, val);                   \
    }                                                      \
  } while (0)

#define REX_MM_LOAD_U16(addr) (REX_IS_MMIO_ADDR(addr) ? (u16)gw2_host->mmio_load(addr) : REX_LOAD_U16(addr))
#define REX_MM_LOAD_U32(addr) (REX_IS_MMIO_ADDR(addr) ? gw2_host->mmio_load(addr) : REX_LOAD_U32(addr))

#define REX_CALL_FUNC(x) x(ctx, base)

#define REX_LOOKUP_FUNC(x, y) \
  (*(PPCFunc**)(x + REX_IMAGE_BASE + REX_IMAGE_SIZE + (u64(u32(y) - REX_CODE_BASE) * 2)))

#define REX_CALL_INDIRECT_FUNC(x)                                                               \
  do {                                                                                          \
    u32 target_ = (u32)(x);                                                                     \
    PPCFunc* function_ = nullptr;                                                               \
    if ((u32)(target_ - REX_CODE_BASE) < REX_CODE_SIZE + REX_THUNK_RESERVE_SIZE) [[likely]] {   \
      function_ = REX_LOOKUP_FUNC(base, target_);                                               \
    }                                                                                           \
    if (!function_) [[unlikely]] {                                                              \
      ctx.last_indirect_target = target_;                                                       \
      function_ = gw2_host->resolve_indirect(target_);                                          \
    }                                                                                           \
    function_(ctx, base);                                                                       \
  } while (0)

#define REX_SET_FLUSH_MODE(enable) \
  do { if (enable) ctx.fpscr.enableFlushMode(); else ctx.fpscr.disableFlushMode(); } while (0)

#define REX_UNIMPLEMENTED(addr, opcode) gw2_host->unimplemented(opcode)
#define REX_QUERY_TIMEBASE() gw2_host->timebase()

#define REX_CHECK_GLOBAL_LOCK() gw2_host->check_global_lock()
#define REX_ENTER_GLOBAL_LOCK() gw2_host->enter_global_lock()
#define REX_LEAVE_GLOBAL_LOCK() gw2_host->leave_global_lock()

inline void ppc_trap(PPCContext& ctx, u8* base, u16 type) { gw2_host->trap(type, base, ctx.r3.u32, ctx.r4.u16); }

// gw2_jump.S. Like the C functions, without the stack unwinding the Windows version of longjmp does.
extern "C" __attribute__((returns_twice)) int gw2_setjmp(void* slot);
extern "C" [[noreturn]] void gw2_longjmp(void* slot, int value);

#define ppc_setjmp(guest_buffer) gw2_setjmp(gw2_host->jump_slot(guest_buffer))

[[noreturn]] inline void ppc_longjmp(u32 guest_buffer, int value) {
  gw2_longjmp(gw2_host->jump_slot(guest_buffer), value);
}

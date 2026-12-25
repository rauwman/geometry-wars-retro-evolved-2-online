#pragma once
// Stands in for the SDK's rex/ppc/image.h: what the generated code tells about the game's image.
#include <array>

#include <rex/ppc/recompiled_code.h>

namespace rex::ppc {

struct PPCCodegenFlags {
  bool skip_lr, ctr_as_local, xer_as_local, reserved_as_local, skip_msr, cr_as_local, non_argument_as_local,
      non_volatile_as_local;
};

struct PPCCallUsage {
  u32 address;
  u8 gpr_mask;
  u16 fpr_mask;
};

struct PPCImage {
  u32 code_base, code_size, image_base, image_size, function_table_base;
  const PPCFuncMapping* func_mappings;
  bool shim_heap;
  PPCCodegenFlags codegen_flags;
  const void* (*recompiled_code)();
  const PPCCallUsage* call_usage;
  std::array<u8, 0x14> section_digest;
};

}  // namespace rex::ppc

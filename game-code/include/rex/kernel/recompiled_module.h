#pragma once
// Stands in for the SDK's rex/kernel/recompiled_module.h. The generated code defines such a module, but the program has
// its own (src/game_module.cpp), so this one is empty.
#include <rex/ppc/image.h>

namespace rex::kernel {
struct RecompiledModule {
  constexpr RecompiledModule(const char*, const ppc::PPCImage&) {}
};
}  // namespace rex::kernel

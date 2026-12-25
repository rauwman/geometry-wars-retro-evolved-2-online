#pragma once
// What the program and the game module exchange. The module holds the game's own code, translated on the player's
// computer from their copy; it has no other connection to the program or the system.

#include <stddef.h>
#include <stdint.h>

#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

namespace gw2 {

// Raised with every change to this file, gw2_hooks.inc or gw2_imports.inc.
constexpr uint32_t kGameModuleAbi = 102;

struct GameModuleHost {
  uint32_t abi;
  PPCFunc* const* imports;  // in the order of gw2_imports.inc
  PPCFunc* const* hooks;    // in the order of the GW2_HOOK lines of gw2_hooks.inc
  PPCFunc* (*resolve_indirect)(uint32_t guest_address);
  void (*mmio_store)(uint32_t address, uint32_t value);
  uint32_t (*mmio_load)(uint32_t address);
  uint64_t (*timebase)();
  void (*trap)(PPCContext& ctx, uint8_t* base, uint16_t type);
  void (*unimplemented)(const char* opcode);  // does not return
  void* (*jump_slot)(uint32_t guest_buffer);  // kJumpSlotSize bytes of this thread, the same for the same buffer
  double (*fma)(double, double, double);
  float (*log2f)(float);
  float (*exp2f)(float);
  void* (*memcpy)(void*, const void*, size_t);
  void* (*memmove)(void*, const void*, size_t);
  void* (*memset)(void*, int, size_t);
  int (*memcmp)(const void*, const void*, size_t);
};

constexpr size_t kJumpSlotSize = 256;

struct GameModule {
  uint32_t abi;
  const PPCFuncMapping* functions;  // every function by guest address, ends with {0, nullptr}
  const rex::ppc::PPCCallUsage* call_usage;  // the argument registers each function reads, ends with address 0
  const uint8_t* section_digest;             // 20 bytes: names the executable the code was made from
  PPCFunc* const* originals;        // the replaced functions' own code, in the order of the GW2_HOOK lines
  PPCFunc* const* calls;            // in the order of the GW2_CALL lines
  const uint8_t* code_begin;  // the section "rexguest". Both null on Windows, where the file itself tells
  const uint8_t* code_end;
};

// The module's only export. Returns nullptr when the versions differ.
using GameModuleEntry = const GameModule* (*)(const GameModuleHost*);
constexpr const char* kGameModuleEntry = "gw2_game_module";

}  // namespace gw2

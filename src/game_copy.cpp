#include "game_copy.h"

#include <rex/filesystem/file_system_factory.h>

namespace gw2 {

std::string ReadGameFile(const std::filesystem::path& copy, const std::string& name) {
  constexpr uint64_t kMostBytes = 64u << 20;
  auto* factory = REX_FILES();
  if (!factory) return {};
  const auto files = factory->Create();
  rex::filesystem::StandardMounts mounts;
  mounts.game_root = copy;
  if (!files->ConfigureStandardMounts(mounts)) return {};
  auto opened = files->Open("game:\\" + name, {.require_file = true});
  if (!opened) return {};
  std::string bytes;
  char part[65536];
  while (bytes.size() < kMostBytes) {
    const auto read = opened->file->Read({reinterpret_cast<rex::u8*>(part), sizeof(part)}, bytes.size());
    if (!read || *read == 0) break;
    bytes.append(part, *read);
  }
  return bytes;
}

}  // namespace gw2

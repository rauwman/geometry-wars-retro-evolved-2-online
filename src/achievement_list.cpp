#include "achievement_list.h"

#include <cstring>
#include <fstream>
#include <span>
#include <vector>

#include <rex/filesystem/file_system_factory.h>
#include <rex/filesystem/xdbf.h>
#include <rex/filesystem/xex.h>
#include <rex/kernel/types/xex.h>

namespace gw2 {

bool WriteAchievementList(const std::string& xex, const std::filesystem::path& list, const std::filesystem::path& pictures) {
  constexpr size_t kMostBytes = 256u << 20;
  auto* factory = REX_FILES();
  if (!factory || xex.empty()) return false;
  const std::span file(reinterpret_cast<const rex::u8*>(xex.data()), xex.size());
  const auto image = factory->ParseXEX(file);
  if (!image || (*image)->GetImageSize() > kMostBytes) return false;
  const auto* resources = (*image)->GetOptHeader<rex::kernel::XEXOptResourceInfo>(rex::kernel::kXEXHeaderResourceInfo);
  if (!resources || resources->size < 4) return false;
  std::vector<rex::u8> bytes((*image)->GetImageSize());
  if (!(*image)->Decode(file, bytes)) return false;
  // The resource with the number of the title as its name holds what the console shows about the game.
  const uint32_t start = (*image)->GetSecurity().load_address;
  for (uint32_t i = 0; i < (resources->size - 4) / sizeof(rex::kernel::XEXResource); ++i) {
    const auto& resource = resources->resources[i];
    const uint32_t at = resource.address - start, size = resource.size;
    if (std::memcmp(resource.name, "584108FF", 8) != 0 || at > bytes.size() || size > bytes.size() - at) continue;
    const auto data = factory->OpenXDBF(bytes.data() + at, size);
    if (!data || !data->IsValid()) return false;
    std::error_code ec;
    std::filesystem::create_directories(pictures, ec);
    std::ofstream out(list, std::ios::binary);
    const auto language = data->GetDefaultLanguage();
    for (const auto& a : data->GetAchievements()) {
      out << a.id << '\t' << data->GetStringTableEntry(language, a.label_id) << '\t' << data->GetStringTableEntry(language, a.unachieved_id)
          << '\t' << data->GetStringTableEntry(language, a.description_id) << '\n';
      if (const auto picture = data->GetEntry(rex::filesystem::XDBFSection::kImage, a.image_id); picture && picture.size) {
        std::ofstream(pictures / (std::to_string(uint32_t(a.id)) + ".png"), std::ios::binary)
            .write(reinterpret_cast<const char*>(picture.buffer), std::streamsize(picture.size));
      }
    }
    return bool(out);
  }
  return false;
}

}  // namespace gw2

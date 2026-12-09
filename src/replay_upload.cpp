#include "replay_upload.h"

#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "replay_file.h"

namespace gw2::replay_upload {
namespace {

std::filesystem::path ReplayPath(const std::filesystem::path& dir, uint32_t view) {
  return dir / (std::to_string(view) + ".gw2r");
}

std::filesystem::path MarkerPath(const std::filesystem::path& dir, uint32_t view) {
  return dir / (std::to_string(view) + ".sent");
}

bool ReadAll(const std::filesystem::path& path, std::string* out, uintmax_t max_bytes) {
  std::error_code ec;
  const uintmax_t size = std::filesystem::file_size(path, ec);
  if (ec || size == 0 || size > max_bytes) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return out->size() == size;
}

}  // namespace

std::vector<online::PendingReplay> ListPending(const std::filesystem::path& dir) {
  std::vector<online::PendingReplay> pending;
  for (uint32_t view = 0; view < replay_file::kModeCount; ++view) {
    std::string file;
    if (!ReadAll(ReplayPath(dir, view), &file, replay_file::kMaxFileBytes)) continue;

    replay_file::Replay replay;
    std::string error;
    const auto* bytes = reinterpret_cast<const uint8_t*>(file.data());
    if (!replay_file::Decode({bytes, file.size()}, &replay, &error)) continue;
    if (replay.mode != view || replay.score == 0) continue;

    std::string marker;
    if (ReadAll(MarkerPath(dir, view), &marker, 32) && marker == std::to_string(replay.score)) continue;

    online::PendingReplay entry;
    entry.view = view;
    entry.score = replay.score;
    entry.file = std::move(file);
    pending.push_back(std::move(entry));
  }
  return pending;
}

void MarkSent(const std::filesystem::path& dir, uint32_t view, int64_t score) {
  std::ofstream out(MarkerPath(dir, view), std::ios::binary | std::ios::trunc);
  out << score;
}

}  // namespace gw2::replay_upload

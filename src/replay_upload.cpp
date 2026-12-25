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

std::filesystem::path MarkerPath(const std::filesystem::path& dir, uint32_t view, const char* extension) {
  return dir / (std::to_string(view) + extension);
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

bool HasMarker(const std::filesystem::path& path, int64_t score) {
  std::string marker;
  return ReadAll(path, &marker, 32) && marker == std::to_string(score);
}

void WriteMarker(const std::filesystem::path& path, int64_t score) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << score;
}

}  // namespace

std::vector<online::PendingReplay> ListPending(const std::filesystem::path& dir, uint32_t engine_revision) {
  std::vector<online::PendingReplay> pending;
  for (uint32_t view = 0; view < replay_file::kModeCount; ++view) {
    std::string file;
    if (!ReadAll(ReplayPath(dir, view), &file, replay_file::kMaxFileBytes)) continue;

    replay_file::Replay replay;
    std::string error;
    const auto* bytes = reinterpret_cast<const uint8_t*>(file.data());
    if (!replay_file::Decode({bytes, file.size()}, &replay, &error)) continue;
    if (replay.mode != view || replay.score == 0) continue;

    if (HasMarker(MarkerPath(dir, view, ".sent"), replay.score)) continue;

    online::PendingReplay entry;
    entry.view = view;
    entry.score = replay.score;
    entry.file = std::move(file);
    entry.older_game = replay.game_build < engine_revision;
    pending.push_back(std::move(entry));
  }
  return pending;
}

void MarkSent(const std::filesystem::path& dir, uint32_t view, int64_t score) {
  WriteMarker(MarkerPath(dir, view, ".sent"), score);
}

bool MarkRefused(const std::filesystem::path& dir, uint32_t view, int64_t score) {
  const std::filesystem::path path = MarkerPath(dir, view, ".refused");
  if (HasMarker(path, score)) return false;
  WriteMarker(path, score);
  return true;
}

}  // namespace gw2::replay_upload

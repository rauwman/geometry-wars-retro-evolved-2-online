#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "online_client.h"

// Which saved replays still have to go to the server. The recorder writes <mode>.gw2r into the account's replay folder
// (a new record replaces the old file); a marker <mode>.sent next to it holds the score of the file the server took, so
// a file stays on disk after the upload and is not sent twice. <mode>.refused does the same for the notice about a score
// the server refused: such a file is offered again, but the player is told once. Nothing here touches the runtime.
namespace gw2::replay_upload {

// The replays in `dir` that are valid, belong to their mode and are not marked as sent for their score. A file that
// does not decode is left alone (and not offered). `engine_revision` is the running game's: a file with a smaller one
// comes from an older version.
std::vector<online::PendingReplay> ListPending(const std::filesystem::path& dir, uint32_t engine_revision);

// Remembers that the server took the replay of `view` with this score.
void MarkSent(const std::filesystem::path& dir, uint32_t view, int64_t score);

// Remembers that the server refused the replay of `view` with this score. False when that was known already.
bool MarkRefused(const std::filesystem::path& dir, uint32_t view, int64_t score);

}  // namespace gw2::replay_upload

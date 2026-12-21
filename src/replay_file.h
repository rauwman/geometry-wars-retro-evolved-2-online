#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// The .gw2r replay file (format 1): the inputs of one round, enough to play it again on the same game build.
// The reader treats the file as hostile input: every size is bounded before anything is allocated, and the whole file
// is protected by a CRC (against damage, not against forgery).
//
// Layout, little endian. Header (not compressed):
//   "GW2R", format u16, flags u16, game_build u32, mode u8, pad_count u8, reserved u16 (0), seed u32, steps u32,
//   real_ms u32, score u32, start_utc i64, end_utc i64, utc_offset_minutes i16, version_length u8, version bytes,
//   payload_size u32, raw_size u32, crc32 u32 (over everything before it and the payload)
// Payload (deflate of raw_size bytes): for each pad, for each step a 12-byte row (buttons u16, lt u8, rt u8, lx ly rx ry
// i16), every byte stored as the difference to the same byte of the previous row; then voice_count u32 and that many
// step numbers u32; then unplugged_count u32 and that many (pad u8, step u32, result u32).
// From game_build 2 on (the header stays format 1, the server reads only the header) the payload goes on with
// buffer_full_count u32 and that many call numbers u32, increasing; then checksum_count u32 (always
// ceil(steps / kChecksumSteps)) and that many checksums u32.
namespace gw2::replay_file {

constexpr uint16_t kFormat = 1;
constexpr uint32_t kMaxFileBytes = 1u << 20;  // 1 MB, the server's limit too
constexpr uint32_t kMaxSteps = 216000;        // one hour of 60 steps per second
constexpr uint8_t kMaxPads = 4;
constexpr uint8_t kModeCount = 6;  // 0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism, 5 King
constexpr size_t kMaxVersionText = 32;
constexpr uint16_t kFlagSlow = 1;  // the round ran below half of real time
constexpr uint32_t kFirstBuildWithChecks = 2;  // game_build from which the payload has the buffer and checksum lists
constexpr uint32_t kChecksumSteps = 60;        // one checksum per second of steps, taken before steps 0, 60, 120, ...
constexpr uint32_t kMaxBufferFullPerStep = 64; // bound for the buffer list (a round of 10890 steps had 75 entries)

struct PadRow {
  uint16_t buttons = 0;
  uint8_t lt = 0, rt = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
  uint32_t result = 0;  // the pad read's result: 0 = connected, anything else = unplugged (the other fields are zero)
  bool operator==(const PadRow&) const = default;
};

struct Replay {
  uint16_t flags = 0;
  uint32_t game_build = 0;  // the replay-engine revision; playback only on an equal one
  uint8_t mode = 0;
  uint32_t seed = 0;
  uint32_t score = 0;    // what the game showed at the end (display, and the server's check against the record)
  uint32_t real_ms = 0;  // wall-clock length of the round
  int64_t start_utc = 0, end_utc = 0;  // seconds since 1970, from the client's clock
  int16_t utc_offset_minutes = 0;
  std::string client_version;                // printable ASCII, at most kMaxVersionText characters
  std::vector<std::vector<PadRow>> pads;     // pads[pad][step]; 1 to kMaxPads pads of equal length
  std::vector<uint32_t> voice_steps;         // Sequence: steps at which the announcement had finished, increasing
  // game_build 2 on: the effects' "draw buffer full" checks (sub_82062FC8) of the round, counted from 0, that said
  // full. The render thread empties that buffer, so the answer depends on its timing; the playback answers from here.
  std::vector<uint32_t> buffer_full;
  // game_build 2 on: a checksum of the game state before every kChecksumSteps-th step, so a playback that goes another
  // way tells where.
  std::vector<uint32_t> checksums;

  static uint32_t ChecksumCount(uint32_t steps) { return (steps + kChecksumSteps - 1) / kChecksumSteps; }

  uint32_t steps() const { return pads.empty() ? 0 : static_cast<uint32_t>(pads[0].size()); }
  bool operator==(const Replay&) const = default;
};

// Fails (false, and a reason in *error) when the replay breaks a limit or does not compress under kMaxFileBytes.
bool Encode(const Replay& replay, std::vector<uint8_t>* out, std::string* error);

// Fails (false, and a reason in *error) for anything that is not exactly what Encode writes.
bool Decode(std::span<const uint8_t> file, Replay* out, std::string* error);

}  // namespace gw2::replay_file

#include "replay_file.h"

#include <algorithm>
#include <cstring>

#include "updater/third_party/miniz/miniz.h"

namespace gw2::replay_file {
namespace {

constexpr char kMagic[4] = {'G', 'W', '2', 'R'};
constexpr size_t kRowBytes = 12;
constexpr size_t kFixedHeader = 4 + 2 + 2 + 4 + 1 + 1 + 2 + 4 + 4 + 4 + 4 + 8 + 8 + 2 + 1;  // up to the version text
constexpr size_t kTrailer = 4 + 4 + 4;                                                       // payload_size, raw_size, crc32

class Writer {
 public:
  void U8(uint8_t v) { bytes.push_back(v); }
  void U16(uint16_t v) { Put(v, 2); }
  void U32(uint32_t v) { Put(v, 4); }
  void U64(uint64_t v) { Put(v, 8); }
  void Raw(const void* data, size_t size) {
    const auto* p = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), p, p + size);
  }
  std::vector<uint8_t> bytes;

 private:
  void Put(uint64_t v, int n) {
    for (int i = 0; i < n; ++i) bytes.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
};

class Reader {
 public:
  explicit Reader(std::span<const uint8_t> data) : data_(data) {}
  size_t left() const { return data_.size() - pos_; }
  bool U8(uint8_t* v) { return Get(v, 1); }
  bool U16(uint16_t* v) { return Get(v, 2); }
  bool U32(uint32_t* v) { return Get(v, 4); }
  bool U64(uint64_t* v) { return Get(v, 8); }
  const uint8_t* Take(size_t n) {
    if (left() < n) return nullptr;
    const uint8_t* p = data_.data() + pos_;
    pos_ += n;
    return p;
  }

 private:
  template <typename T>
  bool Get(T* v, int n) {
    if (left() < static_cast<size_t>(n)) return false;
    uint64_t r = 0;
    for (int i = 0; i < n; ++i) r |= static_cast<uint64_t>(data_[pos_ + i]) << (8 * i);
    pos_ += n;
    *v = static_cast<T>(r);
    return true;
  }
  std::span<const uint8_t> data_;
  size_t pos_ = 0;
};

bool Fail(std::string* error, const char* why) {
  if (error) *error = why;
  return false;
}

bool PrintableVersion(const std::string& text) {
  if (text.size() > kMaxVersionText) return false;
  return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7F; });
}

void PackRow(const PadRow& row, uint8_t out[kRowBytes]) {
  const PadRow zero;
  const PadRow& r = row.result ? zero : row;  // an unplugged pad has no state
  out[0] = static_cast<uint8_t>(r.buttons);
  out[1] = static_cast<uint8_t>(r.buttons >> 8);
  out[2] = r.lt;
  out[3] = r.rt;
  const int16_t sticks[4] = {r.lx, r.ly, r.rx, r.ry};
  for (int i = 0; i < 4; ++i) {
    out[4 + 2 * i] = static_cast<uint8_t>(sticks[i]);
    out[5 + 2 * i] = static_cast<uint8_t>(static_cast<uint16_t>(sticks[i]) >> 8);
  }
}

PadRow UnpackRow(const uint8_t in[kRowBytes]) {
  PadRow r;
  r.buttons = static_cast<uint16_t>(in[0] | (in[1] << 8));
  r.lt = in[2];
  r.rt = in[3];
  int16_t* sticks[4] = {&r.lx, &r.ly, &r.rx, &r.ry};
  for (int i = 0; i < 4; ++i) *sticks[i] = static_cast<int16_t>(in[4 + 2 * i] | (in[5 + 2 * i] << 8));
  return r;
}

// The most bytes a raw payload of this size class can hold (rows, then the event lists).
uint64_t MaxRawBytes(uint32_t pads, uint32_t steps, uint32_t game_build) {
  const uint64_t rows = static_cast<uint64_t>(pads) * steps * kRowBytes;
  uint64_t max = rows + 4 + 4ull * steps + 4 + 9ull * pads * steps;
  if (game_build >= kFirstBuildWithChecks) {
    max += 4 + 4ull * kMaxBufferFullPerStep * steps + 4 + 4ull * Replay::ChecksumCount(steps);
  }
  return max;
}

// The lists of game_build 2 on: what Encode writes and Decode accepts.
bool ChecksListsValid(const Replay& replay, uint32_t steps, std::string* error) {
  if (replay.game_build < kFirstBuildWithChecks) {
    if (!replay.buffer_full.empty() || !replay.checksums.empty()) {
      return Fail(error, "buffer or checksum list in a replay of an older build");
    }
    return true;
  }
  if (replay.buffer_full.size() > static_cast<uint64_t>(kMaxBufferFullPerStep) * steps) {
    return Fail(error, "buffer list too long");
  }
  for (size_t i = 1; i < replay.buffer_full.size(); ++i) {
    if (replay.buffer_full[i] <= replay.buffer_full[i - 1]) return Fail(error, "buffer list not increasing");
  }
  if (replay.checksums.size() != Replay::ChecksumCount(steps)) return Fail(error, "checksum count does not match the steps");
  return true;
}

}  // namespace

bool Encode(const Replay& replay, std::vector<uint8_t>* out, std::string* error) {
  if (replay.pads.empty() || replay.pads.size() > kMaxPads) return Fail(error, "pad count out of range");
  const uint32_t steps = replay.steps();
  if (steps == 0 || steps > kMaxSteps) return Fail(error, "step count out of range");
  for (const auto& pad : replay.pads) {
    if (pad.size() != steps) return Fail(error, "pads differ in length");
  }
  if (replay.mode >= kModeCount) return Fail(error, "mode out of range");
  if (replay.flags & ~kFlagSlow) return Fail(error, "unknown flags");
  if (!PrintableVersion(replay.client_version)) return Fail(error, "client version text not allowed");
  for (size_t i = 0; i < replay.voice_steps.size(); ++i) {
    if (replay.voice_steps[i] >= steps || (i && replay.voice_steps[i] <= replay.voice_steps[i - 1])) {
      return Fail(error, "voice steps not increasing or out of range");
    }
  }
  if (!ChecksListsValid(replay, steps, error)) return false;

  Writer raw;
  uint32_t unplugged = 0;
  for (const auto& pad : replay.pads) {
    uint8_t previous[kRowBytes] = {};
    for (const PadRow& row : pad) {
      uint8_t current[kRowBytes];
      PackRow(row, current);
      for (size_t i = 0; i < kRowBytes; ++i) raw.U8(static_cast<uint8_t>(current[i] - previous[i]));
      std::memcpy(previous, current, kRowBytes);
      if (row.result) ++unplugged;
    }
  }
  raw.U32(static_cast<uint32_t>(replay.voice_steps.size()));
  for (uint32_t step : replay.voice_steps) raw.U32(step);
  raw.U32(unplugged);
  for (size_t p = 0; p < replay.pads.size(); ++p) {
    for (uint32_t s = 0; s < steps; ++s) {
      if (replay.pads[p][s].result) {
        raw.U8(static_cast<uint8_t>(p));
        raw.U32(s);
        raw.U32(replay.pads[p][s].result);
      }
    }
  }
  if (replay.game_build >= kFirstBuildWithChecks) {
    raw.U32(static_cast<uint32_t>(replay.buffer_full.size()));
    for (uint32_t call : replay.buffer_full) raw.U32(call);
    raw.U32(static_cast<uint32_t>(replay.checksums.size()));
    for (uint32_t sum : replay.checksums) raw.U32(sum);
  }

  mz_ulong packed_size = mz_compressBound(static_cast<mz_ulong>(raw.bytes.size()));
  std::vector<uint8_t> packed(packed_size);
  if (mz_compress2(packed.data(), &packed_size, raw.bytes.data(), static_cast<mz_ulong>(raw.bytes.size()), 9) != MZ_OK) {
    return Fail(error, "compression failed");
  }
  packed.resize(packed_size);

  Writer file;
  file.Raw(kMagic, 4);
  file.U16(kFormat);
  file.U16(replay.flags);
  file.U32(replay.game_build);
  file.U8(replay.mode);
  file.U8(static_cast<uint8_t>(replay.pads.size()));
  file.U16(0);
  file.U32(replay.seed);
  file.U32(steps);
  file.U32(replay.real_ms);
  file.U32(replay.score);
  file.U64(static_cast<uint64_t>(replay.start_utc));
  file.U64(static_cast<uint64_t>(replay.end_utc));
  file.U16(static_cast<uint16_t>(replay.utc_offset_minutes));
  file.U8(static_cast<uint8_t>(replay.client_version.size()));
  file.Raw(replay.client_version.data(), replay.client_version.size());
  file.U32(static_cast<uint32_t>(packed.size()));
  file.U32(static_cast<uint32_t>(raw.bytes.size()));
  uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, file.bytes.data(), file.bytes.size()));
  crc = static_cast<uint32_t>(mz_crc32(crc, packed.data(), packed.size()));
  file.U32(crc);
  file.Raw(packed.data(), packed.size());
  if (file.bytes.size() > kMaxFileBytes) return Fail(error, "file too large");
  *out = std::move(file.bytes);
  return true;
}

bool Decode(std::span<const uint8_t> file, Replay* out, std::string* error) {
  if (file.size() < kFixedHeader + kTrailer) return Fail(error, "file too short");
  if (file.size() > kMaxFileBytes) return Fail(error, "file too large");
  Reader in(file);
  const uint8_t* magic = in.Take(4);
  if (!magic || std::memcmp(magic, kMagic, 4) != 0) return Fail(error, "not a replay file");

  Replay r;
  uint16_t format = 0, reserved = 0, offset = 0;
  uint8_t pad_count = 0, version_length = 0;
  uint32_t steps = 0;
  uint64_t start = 0, end = 0;
  in.U16(&format);
  in.U16(&r.flags);
  in.U32(&r.game_build);
  in.U8(&r.mode);
  in.U8(&pad_count);
  in.U16(&reserved);
  in.U32(&r.seed);
  in.U32(&steps);
  in.U32(&r.real_ms);
  in.U32(&r.score);
  in.U64(&start);
  in.U64(&end);
  in.U16(&offset);
  in.U8(&version_length);
  if (format != kFormat) return Fail(error, "unknown format version");
  if (r.flags & ~kFlagSlow) return Fail(error, "unknown flags");
  if (reserved != 0) return Fail(error, "reserved field not zero");
  if (r.mode >= kModeCount) return Fail(error, "mode out of range");
  if (pad_count == 0 || pad_count > kMaxPads) return Fail(error, "pad count out of range");
  if (steps == 0 || steps > kMaxSteps) return Fail(error, "step count out of range");
  if (version_length > kMaxVersionText) return Fail(error, "version text too long");
  const uint8_t* version = in.Take(version_length);
  if (!version) return Fail(error, "file too short");
  r.client_version.assign(reinterpret_cast<const char*>(version), version_length);
  if (!PrintableVersion(r.client_version)) return Fail(error, "client version text not allowed");
  r.start_utc = static_cast<int64_t>(start);
  r.end_utc = static_cast<int64_t>(end);
  r.utc_offset_minutes = static_cast<int16_t>(offset);

  const size_t crc_at = file.size() - in.left() + 8;  // after payload_size and raw_size
  uint32_t payload_size = 0, raw_size = 0, crc = 0;
  if (!in.U32(&payload_size) || !in.U32(&raw_size) || !in.U32(&crc)) return Fail(error, "file too short");
  if (payload_size != in.left()) return Fail(error, "payload size does not match the file");
  if (raw_size > MaxRawBytes(pad_count, steps, r.game_build)) return Fail(error, "raw size out of range");
  const uint8_t* payload = in.Take(payload_size);

  uint32_t check = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, file.data(), crc_at));
  check = static_cast<uint32_t>(mz_crc32(check, payload, payload_size));
  if (check != crc) return Fail(error, "checksum mismatch");

  std::vector<uint8_t> raw(raw_size);
  mz_ulong raw_len = raw_size;
  if (mz_uncompress(raw.data(), &raw_len, payload, payload_size) != MZ_OK || raw_len != raw_size) {
    return Fail(error, "payload does not unpack to the stated size");
  }

  const uint64_t rows_bytes = static_cast<uint64_t>(pad_count) * steps * kRowBytes;
  if (rows_bytes > raw.size()) return Fail(error, "payload too short for the rows");
  r.pads.assign(pad_count, std::vector<PadRow>(steps));
  size_t at = 0;
  for (auto& pad : r.pads) {
    uint8_t previous[kRowBytes] = {};
    for (PadRow& row : pad) {
      uint8_t current[kRowBytes];
      for (size_t i = 0; i < kRowBytes; ++i) current[i] = static_cast<uint8_t>(previous[i] + raw[at++]);
      row = UnpackRow(current);
      std::memcpy(previous, current, kRowBytes);
    }
  }

  Reader tail(std::span<const uint8_t>(raw.data() + at, raw.size() - at));
  uint32_t voice_count = 0;
  if (!tail.U32(&voice_count) || voice_count > steps) return Fail(error, "voice list out of range");
  for (uint32_t i = 0; i < voice_count; ++i) {
    uint32_t step = 0;
    if (!tail.U32(&step) || step >= steps || (i && step <= r.voice_steps.back())) {
      return Fail(error, "voice steps not increasing or out of range");
    }
    r.voice_steps.push_back(step);
  }
  uint32_t unplugged = 0;
  if (!tail.U32(&unplugged) || unplugged > static_cast<uint64_t>(pad_count) * steps) {
    return Fail(error, "unplugged list out of range");
  }
  int64_t last_key = -1;
  for (uint32_t i = 0; i < unplugged; ++i) {
    uint8_t pad = 0;
    uint32_t step = 0, result = 0;
    if (!tail.U8(&pad) || !tail.U32(&step) || !tail.U32(&result)) return Fail(error, "unplugged list cut off");
    const int64_t key = static_cast<int64_t>(pad) * steps + step;
    if (pad >= pad_count || step >= steps || result == 0 || key <= last_key) return Fail(error, "unplugged entry not allowed");
    if (!(r.pads[pad][step] == PadRow{})) return Fail(error, "an unplugged row carries pad state");
    r.pads[pad][step].result = result;
    last_key = key;
  }
  if (r.game_build >= kFirstBuildWithChecks) {
    uint32_t full_count = 0;
    if (!tail.U32(&full_count) || full_count > static_cast<uint64_t>(kMaxBufferFullPerStep) * steps) {
      return Fail(error, "buffer list out of range");
    }
    r.buffer_full.resize(full_count);
    for (uint32_t& call : r.buffer_full) {
      if (!tail.U32(&call)) return Fail(error, "buffer list cut off");
    }
    uint32_t sum_count = 0;
    if (!tail.U32(&sum_count) || sum_count != Replay::ChecksumCount(steps)) {
      return Fail(error, "checksum count does not match the steps");
    }
    r.checksums.resize(sum_count);
    for (uint32_t& sum : r.checksums) {
      if (!tail.U32(&sum)) return Fail(error, "checksum list cut off");
    }
    if (!ChecksListsValid(r, steps, error)) return false;
  }
  if (tail.left() != 0) return Fail(error, "unexpected bytes at the end");
  *out = std::move(r);
  return true;
}

}  // namespace gw2::replay_file

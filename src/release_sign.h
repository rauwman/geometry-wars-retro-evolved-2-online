#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "sha256.h"

// The signature a release puts on requests to its leaderboard server: HMAC-SHA256 with the key built into the release
// (CMake GW2_RELEASE_KEY, "<id>:<64 hex digits>").
namespace gw2::online {

inline std::string HexString(const Sha256::Digest& digest) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (const uint8_t byte : digest) {
    out += kDigits[byte >> 4];
    out += kDigits[byte & 15];
  }
  return out;
}

inline Sha256::Digest Sha256Of(std::string_view data) {
  Sha256 hash;
  hash.Update(data.data(), data.size());
  return hash.Finish();
}

// HMAC (RFC 2104) with a 32-byte key.
inline Sha256::Digest HmacSha256(const std::array<uint8_t, 32>& key, std::string_view data) {
  uint8_t inner_pad[64], outer_pad[64];
  for (size_t i = 0; i < 64; ++i) {
    const uint8_t byte = i < key.size() ? key[i] : 0;
    inner_pad[i] = byte ^ 0x36;
    outer_pad[i] = byte ^ 0x5c;
  }
  Sha256 inner;
  inner.Update(inner_pad, sizeof(inner_pad));
  inner.Update(data.data(), data.size());
  const Sha256::Digest digest = inner.Finish();
  Sha256 outer;
  outer.Update(outer_pad, sizeof(outer_pad));
  outer.Update(digest.data(), digest.size());
  return outer.Finish();
}

struct ReleaseKey {
  std::string id;
  std::array<uint8_t, 32> key{};
};

// False (and `out` untouched) for anything but "<id>:<64 hex digits>".
inline bool ParseReleaseKey(std::string_view spec, ReleaseKey* out) {
  const size_t colon = spec.find(':');
  if (colon == std::string_view::npos || colon == 0 || spec.size() - colon - 1 != 64) return false;
  const auto nibble = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  ReleaseKey parsed;
  parsed.id = std::string(spec.substr(0, colon));
  for (size_t i = 0; i < 32; ++i) {
    const int high = nibble(spec[colon + 1 + 2 * i]), low = nibble(spec[colon + 2 + 2 * i]);
    if (high < 0 || low < 0) return false;
    parsed.key[i] = uint8_t(high << 4 | low);
  }
  *out = parsed;
  return true;
}

// The value of the X-GW2-Sig header. `token` is the account key (empty before there is an account), `score` the
// X-Score header (empty when there is none).
inline std::string RequestSignature(const ReleaseKey& key, std::string_view method, std::string_view path,
                                    std::string_view token, std::string_view score, std::string_view body) {
  std::string text = "gw2-1\n";
  text.append(method).append("\n").append(path).append("\n");
  if (!token.empty()) text += HexString(Sha256Of(token));
  text.append("\n").append(score).append("\n");
  text += HexString(Sha256Of(body));
  return HexString(HmacSha256(key.key, text));
}

}  // namespace gw2::online

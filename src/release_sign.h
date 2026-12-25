#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "sha256.h"

// The signature a release puts on requests to its leaderboard server: HMAC-SHA256 with the key built into the release
// (CMake GW2_RELEASE_KEY, "<id>:<64 hex digits>").
namespace gw2::online {

// HMAC (RFC 2104) with a 32-byte key.
inline Hash Hmac(const Hash& key, std::string_view data) {
  std::string inner(64, '\x36'), outer(64, '\x5c');
  for (size_t i = 0; i < key.size(); ++i) inner[i] ^= char(key[i]), outer[i] ^= char(key[i]);
  const Hash first = Sha256(inner.append(data));
  return Sha256(outer.append(first.begin(), first.end()));
}

struct ReleaseKey {
  std::string id;
  Hash key{};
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
  if (!token.empty()) text += HexText(Sha256(token));
  text.append("\n").append(score).append("\n");
  text += HexText(Sha256(body));
  return HexText(Hmac(key.key, text));
}

}  // namespace gw2::online

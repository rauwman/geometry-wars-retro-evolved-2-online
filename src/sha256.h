#pragma once
// SHA-256 as FIPS 180-4 describes it, of a message that is in memory as a whole.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace gw2 {
using Hash = std::array<uint8_t, 32>;

inline Hash Sha256(std::string_view message) {
  constexpr std::array<uint32_t, 64> kConstants = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
      0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
      0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
      0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
      0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
      0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  std::array<uint32_t, 8> sum = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const auto turned = [](uint32_t x, int a, int b, int c) { return std::rotr(x, a) ^ std::rotr(x, b) ^ std::rotr(x, c); };

  const auto add = [&](const char* block) {
    std::array<uint32_t, 16> words{};  // the newest 16 of the message schedule
    for (size_t i = 0; i < 64; ++i) words[i / 4] = words[i / 4] << 8 | uint8_t(block[i]);
    auto letters = sum;
    for (unsigned round = 0; round < 64; ++round) {
      uint32_t& word = words[round & 15];
      if (round > 15) {
        const uint32_t newer = words[(round + 14) & 15], older = words[(round + 1) & 15];
        word += words[(round + 9) & 15] + (std::rotr(newer, 17) ^ std::rotr(newer, 19) ^ newer >> 10) + (std::rotr(older, 7) ^ std::rotr(older, 18) ^ older >> 3);
      }
      // The eight letters stay in place and their names move on by one every round.
      const auto letter = [&](char name) -> uint32_t& { return letters[(unsigned(name - 'a') - round) & 7]; };
      const uint32_t a = letter('a'), b = letter('b'), e = letter('e');
      const uint32_t step = letter('h') + turned(e, 6, 11, 25) + (letter('g') ^ (e & (letter('f') ^ letter('g')))) + kConstants[round] + word;
      letter('d') += step;
      letter('h') = step + turned(a, 2, 13, 22) + ((a & b) | (letter('c') & (a | b)));
    }
    for (size_t i = 0; i < sum.size(); ++i) sum[i] += letters[i];
  };

  const uint64_t bits = uint64_t(message.size()) * 8;
  for (; message.size() >= 64; message.remove_prefix(64)) add(message.data());
  // The rest, a bit that ends it, zeros, and the length in the last eight bytes of a block.
  std::string rest(message);
  rest += char(0x80);
  rest.resize(rest.size() <= 56 ? 64 : 128);
  for (size_t i = 0; i < 8; ++i) rest[rest.size() - 1 - i] = char(bits >> (8 * i));
  for (size_t at = 0; at < rest.size(); at += 64) add(rest.data() + at);

  Hash hash;
  for (size_t i = 0; i < hash.size(); ++i) hash[i] = uint8_t(sum[i / 4] >> (24 - i % 4 * 8));
  return hash;
}

inline std::string HexText(std::span<const uint8_t> bytes) {
  std::string text;
  for (const uint8_t byte : bytes) {
    for (const int digit : {byte >> 4, byte & 15}) text += "0123456789abcdef"[digit];
  }
  return text;
}
}  // namespace gw2

// Tests of the .gw2r replay file: round trips, limits, damage and hostile input.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "replay_file.h"
#include "updater/third_party/miniz/miniz.h"

using namespace gw2::replay_file;

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) ++g_failures;
}

static Replay Make(uint32_t steps, uint32_t pads, uint8_t mode = 1) {
  Replay r;
  r.game_build = 7;
  r.mode = mode;
  r.seed = 12345;
  r.score = 1234567;
  r.real_ms = steps * 1000 / 60;
  r.start_utc = 1796800000;
  r.end_utc = r.start_utc + steps / 60;
  r.utc_offset_minutes = 60;
  r.client_version = "1.4.0-test";
  r.pads.assign(pads, std::vector<PadRow>(steps));
  for (uint32_t p = 0; p < pads; ++p) {
    for (uint32_t k = 0; k < steps; ++k) {
      PadRow& row = r.pads[p][k];
      row.buttons = (k / 200) % 4 == 1 ? 0x0200 : 0;
      row.lt = k % 700 >= 690 ? 255 : 0;
      row.lx = static_cast<int16_t>(20000.0 * std::sin(k * 0.05 + p));
      row.ly = static_cast<int16_t>(20000.0 * std::cos(k * 0.037));
      row.rx = static_cast<int16_t>(-32768 + (k % 3));  // extreme values survive too
      row.ry = static_cast<int16_t>(32767 - (k % 5));
    }
  }
  return r;
}

// The crc field sits after the version text and the two size fields.
static size_t CrcAt(const std::vector<uint8_t>& f) { return 51 + f[50] + 8; }
static void Reseal(std::vector<uint8_t>& f) {
  const size_t at = CrcAt(f);
  uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, f.data(), at));
  crc = static_cast<uint32_t>(mz_crc32(crc, f.data() + at + 4, f.size() - at - 4));
  for (int i = 0; i < 4; ++i) f[at + i] = static_cast<uint8_t>(crc >> (8 * i));
}
static bool Rejects(const std::vector<uint8_t>& f) {
  Replay out;
  std::string why;
  return !Decode(f, &out, &why) && !why.empty();
}

int main() {
  {
    Replay in = Make(3811, 1);
    in.voice_steps = {736, 1066, 1801};
    in.pads[0][600].result = 1167;
    in.pads[0][600] = PadRow{};
    in.pads[0][600].result = 1167;
    for (int k = 601; k < 700; ++k) { in.pads[0][k] = PadRow{}; in.pads[0][k].result = 1167; }
    std::vector<uint8_t> file;
    std::string why;
    Check(Encode(in, &file, &why), "encode a 3 minute round: " + why);
    Check(file.size() < 60000, "and it is small (" + std::to_string(file.size()) + " bytes)");
    Replay out;
    Check(Decode(file, &out, &why), "decode it: " + why);
    Check(out == in, "the round trip is exact (rows, unplugged steps, voice steps, header)");
  }
  {
    Replay in = Make(500, 4, 5);
    in.flags = kFlagSlow;
    in.pads[2][10].result = 5;
    in.pads[2][10] = PadRow{};
    in.pads[2][10].result = 5;
    std::vector<uint8_t> file;
    Replay out;
    std::string why;
    Check(Encode(in, &file, &why) && Decode(file, &out, &why) && out == in && out.pads.size() == 4,
          "four pads and the slow flag round-trip");
  }
  {
    Replay in = Make(1, 1);
    in.client_version.clear();
    std::vector<uint8_t> file;
    Replay out;
    std::string why;
    Check(Encode(in, &file, &why) && Decode(file, &out, &why) && out == in, "one step, empty version text");
  }

  {  // Encode refuses what the format cannot hold
    std::vector<uint8_t> file;
    std::string why;
    Replay r = Make(10, 1);
    r.pads.clear();
    Check(!Encode(r, &file, &why), "no pads");
    r = Make(10, 5);
    Check(!Encode(r, &file, &why), "five pads");
    r = Make(0, 1);
    Check(!Encode(r, &file, &why), "no steps");
    r = Make(kMaxSteps + 1, 1);
    Check(!Encode(r, &file, &why), "too many steps");
    r = Make(10, 2);
    r.pads[1].pop_back();
    Check(!Encode(r, &file, &why), "pads of different length");
    r = Make(10, 1, 6);
    Check(!Encode(r, &file, &why), "mode 6");
    r = Make(10, 1);
    r.client_version = std::string(33, 'a');
    Check(!Encode(r, &file, &why), "version text too long");
    r.client_version = "a\nb";
    Check(!Encode(r, &file, &why), "version text with a control character");
    r = Make(10, 1);
    r.voice_steps = {5, 5};
    Check(!Encode(r, &file, &why), "voice steps not increasing");
    r.voice_steps = {10};
    Check(!Encode(r, &file, &why), "voice step beyond the round");
    r = Make(10, 1);
    r.flags = 2;
    Check(!Encode(r, &file, &why), "unknown flag");
    // incompressible noise: 216000 steps do not fit in 1 MB
    std::mt19937 rng(1);
    r = Make(kMaxSteps, 1);
    for (PadRow& row : r.pads[0]) {
      row.buttons = static_cast<uint16_t>(rng());
      row.lx = static_cast<int16_t>(rng());
      row.ly = static_cast<int16_t>(rng());
      row.rx = static_cast<int16_t>(rng());
      row.ry = static_cast<int16_t>(rng());
    }
    Check(!Encode(r, &file, &why) && why == "file too large", "a noise round over the 1 MB limit is refused");
  }

  {  // damage
    std::vector<uint8_t> file;
    std::string why;
    Replay in = Make(300, 2);
    in.voice_steps = {3};
    Encode(in, &file, &why);
    bool all_cut = true;
    for (size_t n = 0; n < file.size(); ++n) {
      if (!Rejects(std::vector<uint8_t>(file.begin(), file.begin() + n))) all_cut = false;
    }
    Check(all_cut, "every truncation is rejected");
    bool all_flipped = true;
    for (size_t i = 0; i < file.size(); ++i) {
      std::vector<uint8_t> f = file;
      f[i] ^= 0x01;
      if (!Rejects(f)) all_flipped = false;
    }
    Check(all_flipped, "every single flipped bit is rejected");
    std::vector<uint8_t> more = file;
    more.push_back(0);
    Check(Rejects(more), "a trailing byte is rejected");
    Check(Rejects({}), "an empty file is rejected");
  }

  {  // hostile files with a valid checksum
    std::vector<uint8_t> file;
    std::string why;
    Replay in = Make(300, 1);
    Encode(in, &file, &why);
    auto put32 = [](std::vector<uint8_t>& f, size_t at, uint32_t v) {
      for (int i = 0; i < 4; ++i) f[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    // offsets: steps at 20, pad_count at 13, mode at 12, raw_size at crc-4
    std::vector<uint8_t> f = file;
    put32(f, 20, 0xFFFFFFFFu);
    Reseal(f);
    Check(Rejects(f), "a huge step count with a valid checksum");
    f = file;
    put32(f, 20, kMaxSteps + 1);
    Reseal(f);
    Check(Rejects(f), "one step over the limit");
    f = file;
    f[13] = 9;
    Reseal(f);
    Check(Rejects(f), "nine pads");
    f = file;
    f[12] = 200;
    Reseal(f);
    Check(Rejects(f), "mode 200");
    f = file;
    f[14] = 1;
    Reseal(f);
    Check(Rejects(f), "reserved field set");
    f = file;
    put32(f, CrcAt(f) - 4, 0x7FFFFFFFu);
    Reseal(f);
    Check(Rejects(f), "a raw size far beyond the bound (a decompression bomb)");
    f = file;
    put32(f, CrcAt(f) - 4, 1000);
    Reseal(f);
    Check(Rejects(f), "a raw size that does not match the payload");
    f = file;
    f[4] = 2;
    Reseal(f);
    Check(Rejects(f), "an unknown format version");
    f = file;
    f[0] = 'X';
    Reseal(f);
    Check(Rejects(f), "a wrong magic");
    f = file;
    f[50] = 40;  // a version length past the limit
    Reseal(f);
    Check(Rejects(f), "a version length over the limit");
    f = file;
    f[51] = 0x07;  // a control character in the version text
    Reseal(f);
    Check(Rejects(f), "a control character in the version text");
  }

  {  // random mutations with a repaired checksum never crash and never produce a file Decode accepts silently wrong
    std::vector<uint8_t> file;
    std::string why;
    Replay in = Make(200, 2);
    in.voice_steps = {1, 50};
    in.pads[1][7] = PadRow{};
    in.pads[1][7].result = 9;
    Encode(in, &file, &why);
    std::mt19937 rng(42);
    int accepted_different = 0, accepted_same = 0, rejected = 0;
    for (int i = 0; i < 3000; ++i) {
      std::vector<uint8_t> f = file;
      const int flips = 1 + static_cast<int>(rng() % 3);
      for (int k = 0; k < flips; ++k) f[rng() % f.size()] ^= static_cast<uint8_t>(1 + rng() % 255);
      Reseal(f);
      Replay out;
      if (!Decode(f, &out, &why)) { ++rejected; continue; }
      std::vector<uint8_t> again;
      if (out == in) ++accepted_same;
      else if (Encode(out, &again, &why)) ++accepted_different;  // a different but valid replay must re-encode
    }
    Check(rejected + accepted_same + accepted_different == 3000, "3000 mutated files: no crash (" +
              std::to_string(rejected) + " rejected, " + std::to_string(accepted_different) + " valid but different)");
  }

  std::printf("\n%s: %d failure(s)\n", g_failures ? "REPLAY FILE TESTS FAILED" : "REPLAY FILE TESTS OK", g_failures);
  return g_failures ? 1 : 0;
}

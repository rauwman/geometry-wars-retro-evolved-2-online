// Tests of the saved-replay lookup for the upload: which files are offered, which are left alone, and the sent marker.
// Needs no game files, no network and no ReXGlue.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "replay_file.h"
#include "replay_upload.h"

namespace fs = std::filesystem;
using namespace gw2;

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) ++g_failures;
}

static std::vector<uint8_t> MakeFile(uint8_t mode, uint32_t score) {
  replay_file::Replay r;
  r.game_build = 1;
  r.mode = mode;
  r.seed = 7;
  r.score = score;
  r.real_ms = 1000;
  r.start_utc = 1796800000;
  r.end_utc = r.start_utc + 1;
  r.client_version = "test";
  r.pads.assign(1, std::vector<replay_file::PadRow>(60));
  std::vector<uint8_t> bytes;
  std::string error;
  if (!replay_file::Encode(r, &bytes, &error)) std::printf("encode failed: %s\n", error.c_str());
  return bytes;
}

static void Write(const fs::path& path, const std::vector<uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

int main() {
  const fs::path dir = fs::temp_directory_path() / "gw2_replay_upload_tests";
  fs::remove_all(dir);
  fs::create_directories(dir);

  Check(replay_upload::ListPending(dir / "missing").empty(), "a folder that does not exist offers nothing");
  Check(replay_upload::ListPending(dir).empty(), "an empty folder offers nothing");

  Write(dir / "1.gw2r", MakeFile(1, 5000));
  Write(dir / "4.gw2r", MakeFile(4, 90));
  auto pending = replay_upload::ListPending(dir);
  Check(pending.size() == 2 && pending[0].view == 1 && pending[0].score == 5000 && pending[1].view == 4 &&
            pending[1].score == 90,
        "two valid files are offered with the score from their header");
  Check(!pending.empty() && pending[0].file.size() == MakeFile(1, 5000).size(), "the whole file is carried");

  replay_upload::MarkSent(dir, 1, 5000);
  pending = replay_upload::ListPending(dir);
  Check(pending.size() == 1 && pending[0].view == 4, "a file marked sent for its score is not offered again");
  Check(fs::exists(dir / "1.gw2r"), "the file itself stays on disk");

  Write(dir / "1.gw2r", MakeFile(1, 6000));
  pending = replay_upload::ListPending(dir);
  Check(pending.size() == 2 && pending[0].view == 1 && pending[0].score == 6000,
        "a new record replaces the file and is offered although the old one was sent");

  // Files that must not be offered.
  Write(dir / "2.gw2r", MakeFile(3, 100));  // mode in the header does not match the name
  Write(dir / "3.gw2r", MakeFile(3, 0));    // no score
  {
    auto broken = MakeFile(0, 10);
    broken[broken.size() / 2] ^= 0x40;  // damaged: the checksum fails
    Write(dir / "0.gw2r", broken);
  }
  Write(dir / "5.gw2r", std::vector<uint8_t>{});  // empty
  pending = replay_upload::ListPending(dir);
  bool only_good = pending.size() == 2 && pending[0].view == 1 && pending[1].view == 4;
  Check(only_good, "wrong mode, zero score, damaged and empty files are left alone");
  Write(dir / "6.gw2r", MakeFile(5, 10));  // a seventh name is not a mode
  Check(replay_upload::ListPending(dir).size() == 2, "a file name outside the six modes is ignored");

  fs::remove_all(dir);
  std::printf("\n%s: %d failure(s)\n", g_failures ? "REPLAY UPLOAD TESTS FAILED" : "REPLAY UPLOAD TESTS OK", g_failures);
  return g_failures ? 1 : 0;
}

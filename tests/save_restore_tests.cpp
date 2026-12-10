// Tests of "Restore from server": scores and unlocked modes rebuilt from the server's scores.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "local_stats.h"
#include "save_restore.h"

namespace fs = std::filesystem;

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) ++g_failures;
}

static void Write(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream out(file, std::ios::binary);
  out << text;
}

static std::string Read(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static uint32_t Word(const gw2::GameProfile& p, int i) {
  return uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
}

int main() {
  constexpr uint64_t kXuid = 0xB13EBABEBABEBABEull;

  {
    const gw2::GameProfile p = gw2::DefaultGameProfile();
    Check(Word(p, 0) == 2 && Word(p, 1) == 0x3F800000 && Word(p, 2) == 0x3F800000 && Word(p, 3) == 0 &&
              Word(p, 4) == 2 && Word(p, 11) == 0,
          "a new profile has the game's defaults: only Deadline open");
  }
  {
    gw2::GameProfile p = gw2::DefaultGameProfile();
    gw2::UnlockFromScores(p, {});
    Check(p == gw2::DefaultGameProfile(), "no scores change nothing");
  }
  {
    gw2::GameProfile p = gw2::DefaultGameProfile();
    gw2::UnlockFromScores(p, {{0, 500}});  // Deadline
    Check(Word(p, 4) == 2 && Word(p, 6) == 0, "a Deadline score alone opens nothing more");
  }
  {
    gw2::GameProfile p = gw2::DefaultGameProfile();
    gw2::UnlockFromScores(p, {{1, 500}});  // Evolved, third in the chain
    Check(Word(p, 4) == (2 | 16 | 1), "an Evolved score opens Deadline, King and Evolved");
    Check(Word(p, 6) == 400 && Word(p, 9) == 400, "Deadline and King have full progress");
    Check(Word(p, 5) == 0 && Word(p, 11) == 0, "Evolved has not, and nothing is above a million");
  }
  {
    // A real save: all six modes, four of them above a million (the game had written 0x17 into word 11).
    gw2::GameProfile p = gw2::DefaultGameProfile();
    gw2::UnlockFromScores(
        p, {{0, 18966420}, {1, 30241890}, {2, 893935}, {3, 627140}, {4, 18267200}, {5, 1878085}});
    Check(Word(p, 4) == 0x3F, "scores in every mode open every mode");
    Check(Word(p, 11) == 0x17, "word 11 marks the modes above a million, as the game did");
    bool full = true;
    for (int i = 5; i <= 9; ++i) full = full && Word(p, i) == 400;
    Check(full && Word(p, 10) == 0, "progress is full except for the last mode of the chain");
  }
  {
    gw2::GameProfile p = gw2::DefaultGameProfile();
    p[7] = 0x99;   // an option of the player
    p[19] = 0x3F;  // everything open already
    p[43] = 77;    // progress of Sequence
    p[47] = 0x20;
    gw2::UnlockFromScores(p, {{0, 2000000}});
    Check(p[7] == 0x99 && Word(p, 4) == 0x3F && Word(p, 10) == 77 && Word(p, 11) == (0x20 | 2),
          "options, unlocks and progress already there stay");
  }

  const fs::path root = fs::temp_directory_path() / "gw2_save_restore_tests";
  fs::remove_all(root);
  const gw2::RestoreTargets targets{root / "acc" / "stats.toml", root / "profile" / "63E83FFF", root / "acc"};

  {
    Check(gw2::RestoreSave(targets, kXuid, {{4, 359425}}), "restore into an empty installation");
    gw2::LocalStats stats(targets.stats_file);
    stats.Load();
    Check(stats.Best(kXuid, 4) == 359425, "the server's score is in the stats file");
    Check(fs::file_size(targets.profile_file) == 48, "a profile was created");
    Check(!fs::exists(root / "acc" / "stats.toml.bak"), "nothing to back up");
  }
  {
    const std::string old_stats = Read(targets.stats_file);
    const std::string old_profile = Read(targets.profile_file);
    Check(gw2::RestoreSave(targets, kXuid, {{4, 100}}), "restore over an existing save");
    gw2::LocalStats stats(targets.stats_file);
    stats.Load();
    Check(stats.Best(kXuid, 4) == 100, "a lower server score replaces the local one");
    Check(Read(root / "acc" / "stats.toml.bak") == old_stats && Read(root / "acc" / "profile.bak") == old_profile,
          "the old files are backed up");
    Check(gw2::RestoreSave(targets, kXuid, {{4, 200}}) && Read(root / "acc" / "stats.toml.bak") == old_stats &&
              fs::exists(root / "acc" / "stats.toml.bak2"),
          "a second backup does not overwrite the first");
  }
  {
    const std::string before = Read(targets.stats_file);
    Write(targets.profile_file, "not a profile");
    Check(!gw2::RestoreSave(targets, kXuid, {{4, 300}}), "a damaged profile stops the restore");
    Check(Read(targets.stats_file) == before && Read(targets.profile_file) == "not a profile", "and nothing changes");
  }

  fs::remove_all(root);
  std::printf(g_failures ? "%d FAILED\n" : "all passed\n", g_failures);
  return g_failures ? 1 : 0;
}

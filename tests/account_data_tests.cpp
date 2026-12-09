// Tests of keeping scores and progress per online account (the first account takes over the existing data).
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "account_data.h"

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

int main() {
  const fs::path root = fs::temp_directory_path() / "gw2_account_data_tests";
  fs::remove_all(root);
  const fs::path live = root / "live";
  const fs::path profile = root / "profile";

  Check(gw2::AccountNameIsSafe("Rauwman"), "a plain name is safe");
  Check(!gw2::AccountNameIsSafe("") && !gw2::AccountNameIsSafe("..") && !gw2::AccountNameIsSafe("a/b") &&
            !gw2::AccountNameIsSafe("a\\b"),
        "names with path parts are not");

  Write(live / "stats.toml", "legacy bests");
  Write(profile / "User" / "63E83FFF", "legacy progress");

  auto first = gw2::ClaimInstallationData(live, profile, "Rauwman");
  Check(first.first_account && first.took_over_now, "the first account takes over");
  Check(Read(gw2::AccountStatsFile(live, "Rauwman")) == "legacy bests", "it gets the legacy bests");
  Check(Read(profile / "Rauwman" / "63E83FFF") == "legacy progress", "and the progress");
  Check(Read(live / "stats.toml") == "legacy bests", "the legacy file stays");

  Write(gw2::AccountStatsFile(live, "Rauwman"), "new best");
  auto again = gw2::ClaimInstallationData(live, profile, "Rauwman");
  Check(again.first_account && !again.took_over_now, "the same account at the next start: nothing carried over");
  Check(Read(gw2::AccountStatsFile(live, "Rauwman")) == "new best", "its bests are not overwritten");

  auto second = gw2::ClaimInstallationData(live, profile, "Test Dummy");
  Check(!second.first_account && !second.took_over_now, "a second account takes over nothing");
  Check(!fs::exists(gw2::AccountStatsFile(live, "Test Dummy")), "it has no bests");
  Check(!fs::exists(profile / "Test Dummy"), "and no progress");

  auto bad = gw2::ClaimInstallationData(live, profile, "../x");
  Check(!bad.first_account, "an unsafe name claims nothing");

  fs::remove_all(root);
  fs::create_directories(root);
  auto fresh = gw2::ClaimInstallationData(root / "live2", root / "profile2", "Anna");
  Check(fresh.first_account && fresh.took_over_now, "a fresh installation: the first account claims (nothing to copy)");
  Check(!fs::exists(gw2::AccountStatsFile(root / "live2", "Anna")), "and has no bests yet");
  Check(!gw2::ClaimInstallationData(root / "live2", root / "profile2", "Ben").first_account, "the next account is not first");

  fs::remove_all(root);
  std::printf("\n%s: %d failure(s)\n", g_failures ? "ACCOUNT DATA TESTS FAILED" : "ACCOUNT DATA TESTS OK", g_failures);
  return g_failures ? 1 : 0;
}

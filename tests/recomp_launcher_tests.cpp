// RecompLauncher's two environment values: the flag that turns the game's own update check off, and the data folder
// that holds everything the game writes. Run: gw2_recomp_launcher_tests

#include <cstdio>

#include "recomp_launcher.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

}  // namespace

int main() {
  std::printf("only RECOMPLAUNCHER=1 counts\n");
  CHECK(gw2::IsRecompLauncherFlag("1"));
  CHECK(!gw2::IsRecompLauncherFlag(""));
  CHECK(!gw2::IsRecompLauncherFlag("0"));
  CHECK(!gw2::IsRecompLauncherFlag("true"));
  CHECK(!gw2::IsRecompLauncherFlag("11"));

  std::printf("the data folder is taken only when it is an absolute path\n");
  CHECK(gw2::RecompLauncherDataPath("").empty());
  CHECK(gw2::RecompLauncherDataPath("recompdata").empty());
  CHECK(gw2::RecompLauncherDataPath("./recompdata").empty());
#if defined(_WIN32)
  CHECK(gw2::RecompLauncherDataPath("C:\\Games\\GW2\\recompdata") == std::filesystem::path("C:\\Games\\GW2\\recompdata"));
#else
  CHECK(gw2::RecompLauncherDataPath("/home/deck/GW2/recompdata") == std::filesystem::path("/home/deck/GW2/recompdata"));
#endif

  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

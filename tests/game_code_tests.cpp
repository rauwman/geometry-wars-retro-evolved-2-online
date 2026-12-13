// The launcher's build of the game code: what its key depends on, and that a failed or cancelled build leaves nothing
// behind. The build itself needs the game and the packaged tools, so it is tested in the program.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "game_code.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                               \
  do {                                                                 \
    ++g_checks;                                                        \
    if (!(condition)) {                                                \
      ++g_failures;                                                    \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    }                                                                  \
  } while (0)

void Write(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

struct Install {
  fs::path root = fs::temp_directory_path() / u8"gw2 game code ü";
  gw2::GameCodePaths paths{root / "program", root / "cache", root / "game/default.xex"};
#if defined(_WIN32)
  fs::path generator = paths.program / "rexglue.exe";
  fs::path compiler = paths.program / "compiler/gw2cc.exe";
#else
  fs::path generator = paths.program / "rexglue";
  fs::path compiler = paths.program / "compiler/gw2cc";
#endif
  Install() {
    fs::remove_all(root);
    Write(paths.xex, "game");
    Write(generator, "not a program");
    Write(compiler, "not a program");
    Write(paths.program / "compiler/geometry_wars_retro_evolved_2_manifest.toml", "[project]\n");
    Write(paths.program / "compiler/config/overrides.toml", "\n");
    Write(paths.program / "compiler/module/gw2_module.cpp", "int a;\n");
  }
  ~Install() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  size_t Leftovers() const {
    size_t count = 0;
    std::error_code ec;
    for (fs::directory_iterator it(paths.cache, ec), end; !ec && it != end; it.increment(ec)) ++count;
    return count;
  }
};

void TestKey() {
  Install install;
  const std::string key = gw2::GameCodeKey(install.paths);
  CHECK(key.size() == 16);
  CHECK(gw2::GameCodeKey(install.paths) == key);
  CHECK(gw2::GameCodeFile(install.paths, key).parent_path() == install.paths.cache / key);

  Write(install.paths.program / "compiler/module/gw2_module.cpp", "int b;\n");
  const std::string other_source = gw2::GameCodeKey(install.paths);
  CHECK(other_source != key);
  Write(install.paths.program / "compiler/module/gw2_module.cpp", "int a;\n");
  CHECK(gw2::GameCodeKey(install.paths) == key);

  Write(install.paths.xex, "other game");
  CHECK(gw2::GameCodeKey(install.paths) != key);
  Write(install.paths.xex, "game");
  Write(install.generator, "another program");
  CHECK(gw2::GameCodeKey(install.paths) != key);

  fs::remove_all(install.paths.program / "compiler");
  CHECK(gw2::GameCodeKey(install.paths).empty());
}

void TestFailure() {
  Install install;
  const gw2::GameCodeResult result = gw2::BuildGameCode(install.paths, nullptr);
  CHECK(result.status == gw2::GameCodeStatus::kFailed);
  CHECK(result.detail.starts_with("the code generator could not be started"));
  CHECK(install.Leftovers() == 0);

  fs::remove_all(install.paths.program / "compiler");
  CHECK(gw2::BuildGameCode(install.paths, nullptr).status == gw2::GameCodeStatus::kFailed);
}

void TestCancel() {
  Install install;
  const gw2::GameCodeResult result = gw2::BuildGameCode(install.paths, [](size_t, size_t) { return false; });
  CHECK(result.status == gw2::GameCodeStatus::kCancelled);
  CHECK(install.Leftovers() == 0);
}

}  // namespace

int main() {
  TestKey();
  TestFailure();
  TestCancel();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}

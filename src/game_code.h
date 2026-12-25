#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

namespace gw2 {

// The program carries no code of the game. This makes it once, on the player's computer, from their default.xex: the
// code generator (rexglue) translates it to C++, and the small compiler that comes with the program (compiler/) turns
// that into the module LoadGameModule loads. Nothing is downloaded, and the result stays in the user data folder.

struct GameCodePaths {
  std::filesystem::path program;  // the folder with the program, rexglue and compiler/
  std::filesystem::path cache;    // holds <key>/<module>, one for each version of the inputs
  std::string xex;                // the bytes of default.xex
};

// Whether this is the default.xex of the one game version the hooks are written for.
bool IsSupportedGame(const std::string& xex);

// Names what the module is made from and with: the game file, the module sources and the tools. Empty when the program
// folder has no compiler/.
std::string GameCodeKey(const GameCodePaths& paths);

// Where the module for this key is, or will be once BuildGameCode has made it.
std::filesystem::path GameCodeFile(const GameCodePaths& paths, const std::string& key);

enum class GameCodeStatus { kBuilt, kCancelled, kFailed };

struct GameCodeResult {
  GameCodeStatus status = GameCodeStatus::kFailed;
  std::filesystem::path file;
  std::string detail;  // for the log, not the UI
};

// Makes the module and puts it in place in one step, so a half-made one is never found. `progress` returns false to
// cancel. Blocks until done and uses every processor; `jobs` limits that for tests.
GameCodeResult BuildGameCode(const GameCodePaths& paths, const std::function<bool(size_t done, size_t total)>& progress,
                             unsigned jobs = 0);

}  // namespace gw2

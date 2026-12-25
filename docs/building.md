# Building Vector Evolved

No game files are in this repository, and neither is the code made from them. The program holds no code of the game: it
translates the `default.xex` of your own copy on your computer, once.

## Windows

Needed: Visual Studio with the C++ workload, its Clang tools and CMake; Git; Python 3 for step 2; about 10 GB of space for
step 1. All commands run in the root of the repository.

1. `.\tools\build-sdk.ps1` downloads the source of the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) 0.15, adds our
   renderer and our changes from `gpu\` and builds it into `sdk\`. Run it again after a change in `gpu\`.
2. `.\tools\build-game-compiler.ps1` builds the small compiler that comes with the program from the source of LLVM. Once.
3. `.\tools\build.ps1` builds `out\build\win-amd64\Release\vector_evolved.exe`.

`.\tools\get-sdk.ps1` downloads the finished SDK instead of step 1. The program runs with it too, but draws through the
slower emulation of the console's graphics chip, and it cannot be packaged.

## Linux

Needed: Clang and lld 20, CMake 3.25, Ninja, Git, Python 3, and
[what SDL needs to build](https://wiki.libsdl.org/SDL3/README-linux).

1. `tools/build-game-compiler.sh` builds the small compiler. Once.
2. `tools/build-linux.sh` builds the SDK with our renderer into `sdk/linux-amd64`, then
   `out/build/linux-amd64/Release/vector_evolved`.

## The game code

A normal start makes the game code when it is missing. `vector_evolved --setup --title.game_root=<your copy>` does it
without a window. Your copy is the package from the console or a folder with the extracted game.

## Leaderboard

A build of your own plays offline: the address of the server is given when a package is made.

## Packages

`.\tools\package.ps1` builds the ZIP for Windows and `tools/package-linux.sh` the AppImage and the `.tar.gz` for Linux, both
into `out/package`. What they take is in the first lines of each script. The program updates itself from such a package on
GitHub.

## Tests

`.\tools\play-replays.ps1 -Replays <folder with .gw2r files>` plays recorded rounds as fast as possible and checks that the
score and the state of the game are the same as in the recording. It expects the extracted game in `assets\`.

## Layout

| Path | Contents |
|---|---|
| `src/main.cpp` | Entry point |
| `recomplauncher.json` | Setup and settings in RecompLauncher |
| `game-code/` | What the game code is compiled with on the player's computer |
| `src/game_copy.cpp` | Reads the player's copy |
| `src/game_code.cpp`, `src/game_module.cpp` | Make that code and load it |
| `gpu/frame_recorder.cpp`, `gpu/frame.h` | Turn the drawing calls of the game into a plain list of what to draw |
| `gpu/vulkan_renderer.cpp`, `gpu/shaders/` | Our renderer and its shaders, built into the SDK's Vulkan driver. `gpu/compile.py` makes `gpu/shaders.h` |
| `gpu/d3d12_*`, `gpu/sdk-changes/` | HDR and direct copies for Direct3D 12, and our changes to the SDK by topic |
| `src/draw_calls.cpp` | Tells the renderer what the game draws, and lets the game sleep while the graphics chip works |
| `src/game_menu.cpp`, `src/menu_*` | The launcher and the menu in the game, and mouse and keyboard in the game's own menus |
| `src/pads.cpp` | Controllers: who plays with which one, and the buttons |
| `src/game_hooks.cpp` | Hooks into the game: input, simulation step, picture, score |
| `src/account_*`, `src/saved_game.cpp` | Saves of each account, and its progress on the server |
| `src/old_version.cpp` | Takes over the saves and settings of versions up to 1.6 |
| `src/updater.cpp` | Looks for a new version and installs it |
| `src/steam_shortcut.cpp`, `src/steam_pictures.cpp` | Adds the game to the player's Steam library, with pictures from the player's copy |
| `src/old_name_win.cpp` | The program's name up to 1.6, for its updater and old shortcuts |
| `packaging/` | What the packages contain besides the program |
| `src/replay_*`, `src/leaderboard_screen.cpp` | Recording, playing and watching rounds |
| `src/score_boards.cpp`, `src/live_answers.cpp`, `src/online_*` | Scores, leaderboards, friends and the account on the server |
| `src/picture.cpp`, `src/overlays.cpp`, `src/vibration.cpp` | Shape and glow of the picture, texts over the game, vibration |
| `third_party/miniz` | Compression of the replay files (MIT) |

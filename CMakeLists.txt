# Vector Evolved, built with the ReXGlue SDK
#
# The program holds no code of the game. It makes that on the player's computer from their default.xex
# (src/game_code.cpp), so building it needs no game files.

cmake_minimum_required(VERSION 3.25)
project(vector_evolved VERSION 1.8.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.15.0 REQUIRED CONFIG)
endif ()

# Host sources. src/main.cpp stays on the executable.
set(VECTOREVOLVED_HOST_SOURCES src/account_progress.cpp src/account_saves.cpp src/old_version.cpp src/saved_game.cpp src/game_code.cpp src/game_copy.cpp src/game_module.cpp src/game_hooks.cpp src/game_menu.cpp src/menu_pages.cpp src/menu_in_game.cpp src/menu_ui.cpp src/menu_keys.cpp src/menu_mouse.cpp src/menu_test.cpp src/online_account.cpp src/live_answers.cpp src/score_boards.cpp src/online_board.cpp
    src/online_client.cpp src/online_http.cpp src/replay_upload.cpp src/main_loop.cpp src/motion_smoothing.cpp
    src/replay_round.cpp src/replay_viewer.cpp src/replay_autostart.cpp src/replay_file.cpp src/pads.cpp src/draw_calls.cpp src/updater.cpp
    src/leaderboard_screen.cpp src/player_profile.cpp src/player_names.cpp src/overlays.cpp src/graphics_cards.cpp src/picture.cpp src/pictures.cpp src/achievement_list.cpp src/vibration.cpp src/steam_shortcut.cpp src/steam_pictures.cpp
    third_party/miniz/miniz.c)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(vector_evolved_common OBJECT ${VECTOREVOLVED_HOST_SOURCES})
rexglue_apply_target_settings(vector_evolved_common)
target_link_libraries(vector_evolved_common PRIVATE rex::sdk)

if (WIN32)
  enable_language(RC)
  add_executable(vector_evolved WIN32 src/main.cpp src/icon.rc)
else ()
  add_executable(vector_evolved src/main.cpp)
endif ()

rexglue_configure_target(vector_evolved)
target_link_libraries(vector_evolved PRIVATE rex::sdk vector_evolved_common ${CMAKE_DL_LIBS})
set(GW2_VERSION_ADDITION "-dev" CACHE STRING "Behind the version number; empty for a release")
target_compile_definitions(vector_evolved PRIVATE GW2_PORT_VERSION="${PROJECT_VERSION}${GW2_VERSION_ADDITION}")
target_compile_definitions(vector_evolved_common PRIVATE GW2_PORT_VERSION="${PROJECT_VERSION}${GW2_VERSION_ADDITION}"
    $<$<PLATFORM_ID:Windows>:_CRT_SECURE_NO_WARNINGS>)
target_include_directories(vector_evolved_common PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" src third_party "${CMAKE_BINARY_DIR}/release_key")
target_include_directories(vector_evolved PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" src)

# The leaderboard server and the release signature key, taken from the environment by the first configure. The key goes
# into a header in the build folder, not to the compiler's command line, and never into the repository.
set(GW2_ONLINE_URL "$ENV{GW2_ONLINE_URL}" CACHE STRING "Leaderboard server built into the program (https://host); empty: none")
target_compile_definitions(vector_evolved PRIVATE GW2_ONLINE_URL="${GW2_ONLINE_URL}")
set(GW2_RELEASE_KEY "$ENV{GW2_RELEASE_KEY}" CACHE STRING "Release signature key (<id>:<64 hex>); empty: none")
if (GW2_RELEASE_KEY AND NOT GW2_RELEASE_KEY MATCHES "^[0-9a-z]+:[0-9a-f]+$")
  message(FATAL_ERROR "GW2_RELEASE_KEY must be <id>:<64 hex digits>")
endif ()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/release_key/gw2_release_key.h"
     CONTENT "#define GW2_RELEASE_KEY \"@GW2_RELEASE_KEY@\"\n" @ONLY)
if (WIN32)
  target_link_libraries(vector_evolved PRIVATE winhttp)
  add_executable(geometry_wars_retro_evolved_2 WIN32 src/old_name_win.cpp src/icon.rc)
endif ()

# What makes the game code on the player's computer: rexglue, and in compiler/ the small compiler of
# tools/build-game-compiler.* with game-code/.
if (WIN32)
  set(GW2_GAME_COMPILER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/game-compiler/win-amd64")
else ()
  set(GW2_GAME_COMPILER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/game-compiler/linux-amd64")
endif ()
get_target_property(GW2_SDK_INCLUDE rex::base INTERFACE_INCLUDE_DIRECTORIES)
list(GET GW2_SDK_INCLUDE 0 GW2_SDK_INCLUDE)
cmake_path(GET GW2_SDK_INCLUDE PARENT_PATH GW2_SDK_DIR)
add_custom_target(vector_evolved_compiler ALL
  COMMAND ${CMAKE_COMMAND} "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}" "-DSDK=${GW2_SDK_DIR}"
          "-DCOMPILER=${GW2_GAME_COMPILER_DIR}" "-DRUNNER=$<TARGET_FILE:rex::rexglue>" "-DWIN32=$<BOOL:${WIN32}>"
          "-DOUT=$<TARGET_FILE_DIR:vector_evolved>" -DPOWERSHELL=powershell
          -P "${CMAKE_CURRENT_SOURCE_DIR}/game-code/stage.cmake"
  VERBATIM)

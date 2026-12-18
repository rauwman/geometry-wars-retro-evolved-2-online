<div align="center">

# Geometry Wars: Retro Evolved 2 - PC Port

### Global leaderboard, replays and smoother play on Windows, Linux and Steam Deck

[![Latest release](https://img.shields.io/github/v/release/rauwman/geometry-wars-retro-evolved-2-online?style=for-the-badge&label=release&color=943cff&labelColor=07101f&cacheSeconds=300)](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/rauwman/geometry-wars-retro-evolved-2-online/total?style=for-the-badge&color=943cff&labelColor=07101f&cacheSeconds=300)](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/releases)
[![Platform](https://img.shields.io/badge/PLATFORM-WINDOWS%20%C2%B7%20LINUX%20%C2%B7%20STEAM%20DECK-943cff?style=for-the-badge&labelColor=07101f)](#download)

</div>

<img width="1920" height="1080" alt="The game's main menu" src="docs/images/main-menu.webp" />

This is an unofficial fan-made PC version of the Xbox 360 game Geometry Wars: Retro Evolved 2, with a global leaderboard, replays, player cards and a native Linux / Steam Deck build. It is based on [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled), which statically recompiled the game to a native program with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). The original port is their work, with all credit to them; this project is now developed on its own. It is not affiliated with or endorsed by the game's makers or publishers. **No game files are included.** The download contains no game files and no game code: on the first start, the launcher builds the game code on your PC from your own copy.

## What this version adds

- **Online name.** The launcher has an **Online** page: pick a name (checked while you type) and create it. No invite and no server address: the global leaderboard comes with the game. The page shows your player card, the leaderboards and your friends.
- **Global leaderboard and friends.** A new record is uploaded in the background together with its replay when a game ends. The game's own **Overall** screen is the global board, **My score** shows you among the players around you, and **Friends** shows you and the friends you added, ranked per mode. Friends are asked by name and need the other player's consent.
- **Replays and player cards.** On a leaderboard, press **Y** on a row to watch that run, or **A** to open the player's card with their records.
- **Account key.** Copy your private key on the Online page; after a reinstall, paste it under **Restore** to get your name back, and **Restore from server** brings back your scores and unlocked modes.
- **Nothing blocks the game.** Without a server or a connection the game shows your own scores, as before.
- **Frame rate follows your screen.** On **Auto** a 90 or 144 Hz screen gets that frame rate on Windows and Linux, while the game itself still runs at 60 steps per second.
- **Controllers.** The launcher works fully with a gamepad, and the first pad to press a button is player one.
- **Drawn natively.** The game is drawn directly with Vulkan instead of emulating the Xbox 360 graphics chip, on Windows and Linux. It needs less power: a Steam Deck takes about 7.8 instead of 15 W at 2560x1440, an RTX 4090 about 43 instead of 64 W at 144 FPS (compared with v1.4.1). On Windows the launcher's **Graphics** page can switch back to **Direct3D 12**.
- **HDR.** With HDR on in Windows, or on a Steam Deck OLED in Game Mode, the launcher's **HDR** row makes the neon light the game adds up go brighter than white.
- **Achievements.** The game's Achievements item and **F7** open the in-game menu (**F1**) on a page with all 12 achievements, their descriptions and the day you unlocked them.
- **Linux / Steam Deck build that runs well.** The native Linux build ran at about 30 FPS on a Steam Deck, with the music slowing down along with it, and stuttered after that was fixed. This project fixes both in the ReXGlue runtime: on the maintainer's Steam Deck the game follows the screen at 60 and 90 Hz. Details: [docs/linux.md](docs/linux.md) and [docs/rexglue-runtime-patch.md](docs/rexglue-runtime-patch.md#why-0058-and-0059).

The leaderboard server is hosted for you at `gw2.rauwman.org`; the launcher has its address built in, so there is nothing to set up. How the game side works is described in [docs/online.md](docs/online.md).

## Vibe-coded

**The changes in this project are vibe-coded** (the online leaderboard, the launcher changes and the runtime fixes): written with heavy AI assistance (Claude) and directed, built and tested by hand by the project's maintainer (rauwman), not hand-written line by line. They work for the maintainer and friends, but have had no independent review. Expect rough edges. The original port (by saulob) also used AI tools, see the [full manual](docs/manual.md#ai-disclosure).

## Download

**GeometryWarsRetroEvolved2-v1.6.1-windows-x64.zip** from the [latest release](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/releases/latest). This project has its own version numbers; this release is based on v0.6.1 of saulob's port. The launcher checks this repository's releases for updates.

You need Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12 and **your own Geometry Wars: Retro Evolved 2 Xbox Live Arcade package**. Extract the ZIP, run `geometry_wars_retro_evolved_2.exe` and install the game from your package on the launcher's **Play** page. The exact game version, launcher pages, saves and troubleshooting are in the [full manual](docs/manual.md).

**Linux / Steam Deck (native, tested on one Steam Deck):** download **GeometryWarsRetroEvolved2Recompiled-v1.6.1-x86_64.tar.gz** from the same release and unpack it (the unpacked AppImage starts with a double click; a bare AppImage download first needs "Is executable" under Properties > Permissions). The game files go into a `game` folder next to the AppImage, installed from your package on the launcher's **Play** page. Steps for the Steam Deck, requirements and known limits are in [docs/linux.md](docs/linux.md). The online leaderboard is built into it too (it needs the system `libcurl.so.4`).

**Frame rate (Steam Deck and every other PC):** the game simulates at 60 steps per second. Leave **Frame rate** on the launcher's **Display** page on **Auto** and it follows your screen. If busy scenes stutter on a faster screen, choose **60 - Original**.

## More

- [Full manual](docs/manual.md): requirements, installing, launcher, building it yourself
- [Global leaderboard and friends](docs/online.md) and [making a release](docs/releasing.md)
- [Original PC port by saulob](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled)

## License

GPL-2.0, see [LICENSE](LICENSE). The ReXGlue license and third-party notices are in [packaging/licenses](packaging/licenses).

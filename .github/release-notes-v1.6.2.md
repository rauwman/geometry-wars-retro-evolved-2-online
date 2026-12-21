## Geometry Wars: Retro Evolved 2 v1.6.2

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New

- **Your progress stays with your online account.** Unlocked modes, progress and achievements are saved with your account and come back when you sign in on another PC or in a fresh folder. Each account has its own achievements; the first account on a PC takes over the ones you already have.

### Fixed

- **Replays of runs with many explosions played back differently.** When a lot was exploding at once, the game could leave out some particles depending on how fast your PC drew the frame, and a replay then took another course. Replays now record this too and play back exactly. Replays recorded with older versions still play; for a few of them the run on screen can differ from the score.
- **Watching a replay no longer unlocks achievements** for the player who watches.

### Good to know

- After the update the launcher builds the game code once more (a few seconds, on the Steam Deck about half a minute).
- Replays recorded with 1.6.2 cannot be watched with 1.6.1 or older; update to watch them.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

### Downloads

- **GeometryWarsRetroEvolved2-v1.6.2-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.6.2-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing on my PC, and VirusTotal scanned the files on 2026-12-21. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.6.2-windows-x64.zip](https://www.virustotal.com/gui/file/ab1e6c42df00a7ad20f9f091da372e24cedb4653872c3294711df84dabdf406e): 0 of 67 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.2-x86_64.AppImage](https://www.virustotal.com/gui/file/0746237899e5811fa63351e2ae85c88cae5d4bd7adf7d09056ead6e6eb251b67): 0 of 65 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.2-x86_64.tar.gz](https://www.virustotal.com/gui/file/273c689349e4773972885c6abdb99606a19292076ea4c59205bff7ce362be65b): 0 of 63 engines

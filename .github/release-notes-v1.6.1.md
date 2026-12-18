## Geometry Wars: Retro Evolved 2 v1.6.1

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### Fixed

- **HDR: blurred glow on some displays.** Some displays report a peak brightness far below what they can show, and the glow then looked washed out. **HDR peak brightness** is now 1000 nits by default instead of the display's reported peak; "Display's peak" is gone. If you chose a value yourself, it stays. On a display that reaches more, you can choose 1500 nits or higher. If your display is rated below 1000 nits and highlights look flat, choose its rating.
- **HDR: the launcher stays in SDR.** With HDR on, the launcher itself was shown in HDR. It now stays in SDR, and the game restarts once with HDR when you press Play.

### Also new

- With HDR active, the frame counter starts with "HDR".

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

### Downloads

- **GeometryWarsRetroEvolved2-v1.6.1-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.6.1-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

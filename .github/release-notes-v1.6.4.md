## Geometry Wars: Retro Evolved 2 v1.6.4

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New

- **HDR glow blending**, a new option for how enemies and particles stand out from bright explosions in HDR. You find it in the launcher under **Graphics** and in the in-game menu (**F1**) on the **HDR** page, where a change shows at once.
  - **Smooth** (recommended for HDR, new default) blends them in softly, without the dark rims.
  - **Vivid** keeps explosions brighter.
  - **Shadowed** puts a dark shadow around them, as up to v1.6.3.
  - **Original** is the game's own look.

### Changed

- **HDR looks different after the update**, because Smooth is the default. Choose **Shadowed** to get the old look back. Without HDR nothing changes.
- With **Direct3D 12**, Shadowed and Original are available, and Shadowed stays the default.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

### Downloads

- **GeometryWarsRetroEvolved2-v1.6.4-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.6.4-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

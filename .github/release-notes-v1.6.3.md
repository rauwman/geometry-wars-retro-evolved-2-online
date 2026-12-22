## Geometry Wars: Retro Evolved 2 v1.6.3

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New

- **The game tells you when the server does not accept a score**, and whether you need to update. Until now this stood only in the log file.

### Changed

- **The Multisampling option is gone** from the launcher and the F1 menu. It never changed the picture, because the game does not use multisampling. Your other graphics settings stay as they are.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

### Downloads

- **GeometryWarsRetroEvolved2-v1.6.3-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.6.3-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing on my PC, and VirusTotal scanned the files on 2026-12-22. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.6.3-windows-x64.zip](https://www.virustotal.com/gui/file/3c8fa10cc12e0d6dd85382f10def570d623bd5cca381665da965ee0f90bdfc58): 0 of 65 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.3-x86_64.AppImage](https://www.virustotal.com/gui/file/f9e071f9ceffa64e84f4ba50c38bf89c364e54819d81d1c770f4e53946a7fc1a): 0 of 59 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.3-x86_64.tar.gz](https://www.virustotal.com/gui/file/ba1788b5db9257426989961d9ad416e2dc006706df27218d73a8af7d2ab090f0): 0 of 62 engines

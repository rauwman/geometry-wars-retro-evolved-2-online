## Geometry Wars: Retro Evolved 2 v1.6.0

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New in this release

- **Less memory with Vulkan.** The parts that emulated the Xbox 360 graphics chip are no longer started: on a test PC about 165 MB less memory, 44 MB less video memory and 25 fewer threads. Picture and power draw stay the same.
- **Linux / Steam Deck:** the game no longer leaves shared memory behind in `/dev/shm` when it is killed.

### Updating

**Please update within two weeks.** After that, older versions can no longer upload scores to the leaderboard.

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

**Keep your account key.** On the launcher's Online page, **Copy account key** copies it; store it somewhere private. With it a reinstalled game gets your name back (**Restore**), and **Restore from server** brings your scores back.

**Using RecompLauncher with a folder you already play from:** the game then looks for its data in `recompdata`, not next to the program. Copy your `user_data` folder (and `game`, if you like) into `recompdata` once, or restore your scores with your account key.

### Downloads

- **GeometryWarsRetroEvolved2-v1.6.0-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.6.0-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing on my PC, and VirusTotal scanned the files on 2026-12-16. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.6.0-windows-x64.zip](https://www.virustotal.com/gui/file/0d5ff9e40102f17dc271119634be0f6a0e005ea7120fd008c22a3ee5e7f14a46): 0 of 64 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.0-x86_64.AppImage](https://www.virustotal.com/gui/file/682e1e5ac202db7e7010ee2b9dcbf358533e0a810ed9555a4aa724588f6f5acd): 0 of 64 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.6.0-x86_64.tar.gz](https://www.virustotal.com/gui/file/1f1ce63d5b67040ec4eac3b2b1acc0954009d6e82ca73177e7ad2397bfe821d5): 0 of 61 engines

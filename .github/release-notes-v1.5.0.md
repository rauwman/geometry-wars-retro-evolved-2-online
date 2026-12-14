## Geometry Wars: Retro Evolved 2 v1.5.0 - Drawn natively, made on your computer

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New in this release

- **Game code made on your computer.** The launcher now makes the game's code on your computer, once, from your own copy of the game. The first start after installing can take up to a minute; after that the game starts as before.
- **Drawn natively.** The game is now drawn directly instead of emulating the Xbox 360 graphics chip. On the Steam Deck at 2560x1440 the chip takes about 7.8 W, against 8.7 W in v1.4.2 and 15 W in v1.4.1, and holds 60 FPS (v1.4.1: about 53).
- **Windows: Vulkan.** Windows draws natively too, with Vulkan. The graphics card needs less power: at 2560x1440 and 144 FPS an RTX 4090 takes about 43 W, against 52 W in v1.4.2 and 64 W in v1.4.1. The launcher's **Graphics** page has a new **Graphics API** choice: **Direct3D 12** goes back to the emulated graphics chip, if Vulkan shows problems on your PC. Without a Vulkan driver the game uses Direct3D 12 by itself.
- **Steam Deck OLED: HDR.** In Game Mode the launcher's **HDR** row now works on Linux too, so the neon light the game adds up goes brighter than white.
- **HDR:** the glow no longer cuts hard-edged dark holes into explosions; it keeps the soft shadow the game has without HDR.
- **Achievements:** the game's Achievements item and **F7** open the in-game menu (F1) on a page with all 12 achievements, their descriptions and the day you unlocked them.
- **Fixed:** the stars no longer shine through the two logo pages at the start.

The picture and the gameplay stay the same. The numbers come from one Steam Deck and one PC, measured with a recorded round.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept. After the update the launcher makes the game's code once (up to a minute).

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

**Keep your account key.** On the launcher's Online page, **Copy account key** copies it; store it somewhere private. With it a reinstalled game gets your name back (**Restore**), and **Restore from server** brings your scores back.

**Using RecompLauncher with a folder you already play from:** the game then looks for its data in `recompdata`, not next to the program. Copy your `user_data` folder (and `game`, if you like) into `recompdata` once, or restore your scores with your account key.

### Downloads

- **GeometryWarsRetroEvolved2-v1.5.0-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.5.0-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing on my PC, and VirusTotal scanned the files on 2026-12-13. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.5.0-windows-x64.zip](https://www.virustotal.com/gui/file/0edc2c889d75b9e0e31491f75e806a47f95b9ea9e3bf05794d05be244c2c3f87): 0 of 66 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.5.0-x86_64.AppImage](https://www.virustotal.com/gui/file/65adeae09dd7173bc17a0b89a25643c6f0207d5d314814940ee31c100b115740): 1 of 63 engines (Microsoft's machine-learning guess `Wacatac.B!ml`; Microsoft Defender itself found nothing in the same file)
- [GeometryWarsRetroEvolved2Recompiled-v1.5.0-x86_64.tar.gz](https://www.virustotal.com/gui/file/5532466a6074149764926cc914965e0e9fb6db409cf64c877996d6a8ac7f16a3): 0 of 62 engines

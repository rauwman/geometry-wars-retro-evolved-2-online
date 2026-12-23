## Vector Evolved v1.6.6

A small update for playing in HDR with Direct3D 12.

### Improved

- **HDR glow blending with Direct3D 12:** **Smooth** and **Vivid** now work there too and look like they do with Vulkan. Enemies and particles in front of a bright explosion no longer cut dark, hard-edged holes into it. Smooth is the default; you can change it in the launcher and in the options menu. On some graphics cards, Intel's among them, Direct3D 12 may still look like Shadowed; choose Vulkan there. ([#23](https://github.com/rauwman/vector-evolved/issues/23))

Nothing changes with Vulkan, the default, or on Linux and the Steam Deck.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

### Downloads

- **VectorEvolved-v1.6.6-windows-x64.zip**: Windows 10 or 11 (64-bit), a graphics card with Vulkan or DirectX 12, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **VectorEvolved-v1.6.6-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.
- The two files that start with **GeometryWarsRetroEvolved2** are the same downloads under the old name. Older versions need them to update themselves.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing, and VirusTotal scanned the files on 2026-12-23. Each report is linked, the numbers are the engines that flagged the file.

- [VectorEvolved-v1.6.6-windows-x64.zip](https://www.virustotal.com/gui/file/033e6b516d1b492db9a1addb353efc689443ecd28f243874f48f4413f1aea7e0): 0 of 65 engines
- [VectorEvolved-v1.6.6-x86_64.AppImage](https://www.virustotal.com/gui/file/6de47a643232e7cc1e3299ab7e0ed60560824f78bfd7ce8cfa0dc5064c3770e6): 0 of 65 engines
- [VectorEvolved-v1.6.6-x86_64.tar.gz](https://www.virustotal.com/gui/file/485f921cda997d16bed2c8cd9fbe4328c9dc9d3a939caf6514e5e5f56d9d0f91): 0 of 63 engines

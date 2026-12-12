## Geometry Wars: Retro Evolved 2 v1.4.2 - Much less power

Based on **v0.6.1** of [saulob's PC port](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled).

### New in this release

- **Steam Deck and Linux:** the game needs much less power, so the Deck stays cooler and quieter and the battery lasts longer. Render resolution 2x (2560x1440) now holds 60 FPS on the Deck; it was about 53 before.

  | Steam Deck, power draw of the chip | v1.4.1 | v1.4.2 |
  |---|---|---|
  | 1280x720 | 9.8 W | 6.2 W |
  | 1920x1080 | 14.9 W | 7.9 W |
  | 2560x1440 | 14.9 W | 8.7 W |

- **Windows:** the graphics card needs less power too. An RTX 4090 takes 47 instead of 82 W at 2560x1440 and 144 FPS.
- **Fixed:** the launcher's friends page showed the message "Mismatching PushID/PopID!" as soon as you had a friend or a request. It was only a display error; your friends and your account were never affected.
- **AppImage:** the part that starts the AppImage is built with the current security updates of its libraries.
- **Launcher:** the header now links straight to this project on GitHub. The credit to saulob's original port is on the **About** page, with a link.

The picture and the gameplay stay the same. The numbers come from one Steam Deck and one PC, measured with a recorded round.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

**Keep your account key.** On the launcher's Online page, **Copy account key** copies it; store it somewhere private. With it a reinstalled game gets your name back (**Restore**), and **Restore from server** brings your scores back.

**Using RecompLauncher with a folder you already play from:** the game then looks for its data in `recompdata`, not next to the program. Copy your `user_data` folder (and `game`, if you like) into `recompdata` once, or restore your scores with your account key.

### Downloads

- **GeometryWarsRetroEvolved2-v1.4.2-windows-x64.zip**: Windows 10 or 11 (64-bit), DirectX 12 graphics card, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.4.2-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing on my PC, and VirusTotal scanned the files on 2026-12-12. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.4.2-windows-x64.zip](https://www.virustotal.com/gui/file/fc65c105bbfae234286b0c7e074ff671ae0545cff57c745d0de6b6b56800be01): 0 of 66 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.4.2-x86_64.AppImage](https://www.virustotal.com/gui/file/fa5cc5d60504bab8271f74ae71e7864ac1b67551da01d01871408e0515bb1dfb): 0 of 64 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.4.2-x86_64.tar.gz](https://www.virustotal.com/gui/file/dd30545939cb36f5bb99c734e8db8d2e6c9010e370ef40fad07358e78d02a288): 0 of 62 engines

### Known limitations

- The RecompLauncher support has not been tried on Linux or the Steam Deck yet.
- Render resolutions above 2560x1440 can drop below 60 FPS on the Steam Deck.
- Linux has only been tested on the Steam Deck.
- Without your account key, only the server's operator can give you your account back, so keep the key (see Updating).
- Everything in [upstream's known limitations](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled/releases/tag/v0.6.1) applies as well.

### Reporting problems

Attach the newest `geometry_wars_retro_evolved_2_*.log` file from the `logs` folder, and for update problems also the log of the update helper, to an [issue](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/issues).

## Geometry Wars: Retro Evolved 2 v1.4.1 - RecompLauncher support

This is an unofficial fork of [saulob/geometry-wars-retro-evolved-2-recompiled](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled), based on **upstream v0.6.1**.

### New in this release

- **RecompLauncher:** every download now carries a `recomplauncher.json`, so [RecompLauncher](https://recomplauncher.com) can install, update and start the game and back up your scores, achievements and account key. You still install your own Xbox Live Arcade package from the game's launcher (**Play** page, **Install from package...**). Started by RecompLauncher, the game keeps its files, `user_data` and `logs` in the `recompdata` folder inside the game's folder, and the launcher's own update check is off, because RecompLauncher installs the updates. Without RecompLauncher nothing changes.
- **For developers:** an optional trace of the graphics device state at each draw (off by default).

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

**Keep your account key.** On the launcher's Online page, **Copy account key** copies it; store it somewhere private. With it a reinstalled game gets your name back (**Restore**), and **Restore from server** brings your scores back.

**Using RecompLauncher with a folder you already play from:** the game then looks for its data in `recompdata`, not next to the program. Copy your `user_data` folder (and `game`, if you like) into `recompdata` once, or restore your scores with your account key.

### Downloads

- **GeometryWarsRetroEvolved2-v1.4.1-windows-x64.zip**: Windows 10 or 11 (64-bit), DirectX 12 graphics card, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time.
- **GeometryWarsRetroEvolved2Recompiled-v1.4.1-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

(to be filled in after `tools\scan-release.ps1`)

### Known limitations

- The RecompLauncher support has not been tried on Linux or the Steam Deck yet.
- Render resolutions above 1280x720 can drop below 60 FPS on the Steam Deck.
- Linux has only been tested on the Steam Deck.
- Without your account key, only the server's operator can give you your account back, so keep the key (see Updating).
- Everything in [upstream's known limitations](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled/releases/tag/v0.6.1) applies as well.

### Reporting problems

Attach the newest `geometry_wars_retro_evolved_2_*.log` file from the `logs` folder, and for update problems also the log of the update helper, to an [issue](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/issues).

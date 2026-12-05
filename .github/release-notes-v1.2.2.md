## Geometry Wars: Retro Evolved 2 v1.2.2 - Smoother on Steam Deck, frame rate follows your screen

This is an unofficial fork of [saulob/geometry-wars-retro-evolved-2-recompiled](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled), based on **upstream v0.6.1**.

### New in this release

- **Linux / Steam Deck stutter fixed:** the hitches of about 3 seconds and the constant stutter are gone. Linux now always presents with VSync, so the VSync setting is no longer shown there.
- **The frame rate follows your screen** on Windows and Linux. With **Auto** (the default) a 90 or 144 Hz screen gets that frame rate, while the game itself still runs at 60 Hz. Choose **60 - Original** to stay at 60.
- **Frame rate moved to the Display page** and lists what the chosen monitor offers (on Linux only the rate currently set). The frame counter and the title options moved there too.
- **Controller:** the first pad to press a button is player one, and the launcher can be used fully with a gamepad.
- **Removed:** the "Unlock all game modes" option.

### Updating

The launcher offers the update itself (**UPDATE NOW**). Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

### Downloads

- **GeometryWarsRetroEvolved2-v1.2.2-windows-x64.zip**: Windows 10 or 11 (64-bit), DirectX 12 graphics card, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time: choose **More info**, then **Run anyway**.
- **GeometryWarsRetroEvolved2Recompiled-v1.2.2-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Known limitations

- Linux and Steam Deck remain experimental and are tested on one Steam Deck.
- On screens faster than 60 Hz, particles, trails and other effects still move at 60 Hz. If busy scenes stutter, choose **60 - Original**.
- A Steam Deck OLED set to 45 Hz runs its screen at 90 Hz and is not completely smooth there. Use 60 Hz.
- In Steam's Desktop Mode, select a gamepad controller layout for the game.
- Scores cannot be verified, so cheating cannot be ruled out. The operator can hide a player or delete a score.
- Everything in [upstream's known limitations](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled/releases/tag/v0.6.1) applies as well.

### Reporting problems

Attach the newest `geometry_wars_retro_evolved_2_*.log` file from the `logs` folder, and for update problems also the log of the update helper, to an [issue](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/issues).

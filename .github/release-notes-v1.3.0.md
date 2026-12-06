## Geometry Wars: Retro Evolved 2 v1.3.0 - The game as it was: no cheats, a safer account key

This is an unofficial fork of [saulob/geometry-wars-retro-evolved-2-recompiled](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled), based on **upstream v0.6.1**.

### New in this release

- **Cheats removed:** the cheat menu (F10), the debug bomb (F9), the Cheats page of the launcher and of the in-game Options menu, and the cheat hooks are gone. Old `gw2_cheat_*` lines in your settings are removed at the first start. Controller vibration is unaffected.
- **Account key in its own file:** the key of your online account is no longer stored in `settings.toml` but in `online_account.key` next to it (on Linux readable only by you). Your account moves over by itself at the first start, you stay signed in. Signing out deletes the file. This keeps the key out of a settings file you might share. It does not protect it from other programs running as you. Keep a copy of your account key (**Copy account key** on the Online page); without it a lost `user_data` folder means a lost account.
- **Ctrl+C, Ctrl+V and Ctrl+X work** in the launcher's text fields (they never did), and so do Shift and Alt shortcuts such as Shift+arrow keys to select text. On Linux the launcher now uses the system clipboard.
- **Linux / Steam Deck:** leaving the launcher or the program, and the end of a self-update, no longer tear the process down the slow way. A desktop freeze on exit after UPDATE NOW has been seen on one Steam Deck.
- **Invite codes are gone for good:** the old `gw2_online_invite` setting is removed at the first start.

### Updating

The launcher offers the update itself (**UPDATE NOW**). Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Linux / Steam Deck:** the fix for the freeze lives in the program that is being replaced, so updating from 1.2.2 with **UPDATE NOW** can still hit it once. Download the AppImage or the `.tar.gz` of this release by hand this time; from 1.3.0 on, UPDATE NOW is fine.

### Downloads

- **GeometryWarsRetroEvolved2-v1.3.0-windows-x64.zip**: Windows 10 or 11 (64-bit), DirectX 12 graphics card, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time: choose **More info**, then **Run anyway**.
- **GeometryWarsRetroEvolved2Recompiled-v1.3.0-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing, and VirusTotal scanned the files on 2026-12-06. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.3.0-windows-x64.zip](https://www.virustotal.com/gui/file/e0887155e64006c1e2d586b27e157169a0642f940f5320fdc6803f3a1938b2ca): 0 of 67 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.3.0-x86_64.AppImage](https://www.virustotal.com/gui/file/2e4ef27d17af7891353dc712880a434046556af32f0472e6b377cfcc33bda2e5): 0 of 63 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.3.0-x86_64.tar.gz](https://www.virustotal.com/gui/file/8898206c87532c68d996fb5de25d1d02bf0732fa4aeb443079813b6466121365): 0 of 62 engines

### Known limitations

- Linux and Steam Deck remain experimental and are tested on one Steam Deck.
- Scores cannot be verified, so cheating cannot be ruled out. The operator can hide a player or delete a score.
- Replays and a way to get your account back without the key are not in this release.
- Everything in [upstream's known limitations](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled/releases/tag/v0.6.1) applies as well.

### Reporting problems

Attach the newest `geometry_wars_retro_evolved_2_*.log` file from the `logs` folder, and for update problems also the log of the update helper, to an [issue](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/issues).

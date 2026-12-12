## Geometry Wars: Retro Evolved 2 v1.4.0 - Replays and player cards

This is an unofficial fork of [saulob/geometry-wars-retro-evolved-2-recompiled](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled), based on **upstream v0.6.1**.

**Update to keep your place on the leaderboard:** from this release on, a score only counts on the global leaderboard together with its replay. Older versions can no longer add scores. Scores already on the board stay.

### New in this release

- **Replays:** when you are signed in and beat your record, the run is saved and uploaded. On a leaderboard, select a row and press **Y** to watch it; **B** stops it. After watching someone else's replay to the end, **R3** reports it. Replays are recorded from this version on, so older records have none.
- **Player cards:** press **A** on a leaderboard row to see when the player joined, their overall rank and their records, watch their replays, and add or remove them as a friend.
- **New Online page:** your player card with overall rank, and three tabs: the leaderboards (your records, friends, everyone), your friends and your account. The launcher's header is flatter and its title sharp.
- **Restore from server:** a new button on the launcher's Online page brings your server scores back to this PC and opens the modes they show you had unlocked. Your old files are backed up first.
- **Names are final:** an online name can no longer be changed. For another name, create a new account.
- **One save per account:** each online account now keeps its own stats. The first account that signs in takes over your existing ones, further accounts start empty.
- **Launcher controls:** **RB** / **LB** (or **Tab** / **Shift+Tab**) switch between the sidebar, the page and the bottom buttons, and the keyboard works while a controller is connected.
- **Fixed:** the Options menu no longer skips two entries per press with a Steam controller layout, and its text is sharp.
- **Fixed:** a controller switched on after the launcher has opened now works there.

No replay is recorded with the frame rate set to 30 or Unlimited, so **scores set that way do not count online**. A run is recorded when it beats your best on this PC, so records you set before this version appear online only once you beat them. Deleting your account also deletes your replays from the server.

### Updating

The launcher offers the update itself (**UPDATE NOW**); that is the safest way. Or extract the ZIP over your old folder; your `game` and `user_data` folders are kept.

**Do not extract into a new folder.** Your profile, stats, achievements and online account key live in the `user_data` folder next to the program, and the download never contains one. If you start from a fresh folder, copy your old `user_data` folder into it first.

**Keep your account key.** On the launcher's Online page, **Copy account key** copies it; store it somewhere private. With it a reinstalled game gets your name back (**Restore**), and **Restore from server** brings your scores back.

### Downloads

- **GeometryWarsRetroEvolved2-v1.4.0-windows-x64.zip**: Windows 10 or 11 (64-bit), DirectX 12 graphics card, latest Microsoft Visual C++ 2015-2022 Redistributable (x64). Extract anywhere you can write to and run `geometry_wars_retro_evolved_2.exe`. The build is not digitally signed, so SmartScreen may warn the first time: choose **More info**, then **Run anyway**.
- **GeometryWarsRetroEvolved2Recompiled-v1.4.0-x86_64.tar.gz** (Linux / Steam Deck): unpack it and start the AppImage with a double click. The bare `.AppImage` is attached too.

Each download has a matching `.sha256` file. Compare the SHA-256 of the file you downloaded with it.

### Virus scan

Microsoft Defender found nothing, and VirusTotal scanned the files on 2026-12-11. Each report is linked, the numbers are the engines that flagged the file.

- [GeometryWarsRetroEvolved2-v1.4.0-windows-x64.zip](https://www.virustotal.com/gui/file/8267ac95ca31318f5da8f8dfca75d737ebef3bc6628e60fbbb3904a739d39a2e): 0 of 66 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.4.0-x86_64.AppImage](https://www.virustotal.com/gui/file/5677f4a07f8996f386d920026e3560c2725d6dc2ed0c3abd884fd1239c3d89df): 0 of 64 engines
- [GeometryWarsRetroEvolved2Recompiled-v1.4.0-x86_64.tar.gz](https://www.virustotal.com/gui/file/3802708593e4d658579b8775999cb47cd5d01b8ebb22461a3b914abe7272d4fe): 0 of 62 engines

### Steam Deck and Linux

The Linux version is no longer experimental. On the Steam Deck it runs well at the original render resolution (1280x720), and the launcher, the overlay and controller input have had many fixes.

### Fair play

Scores come from players' own machines, so cheating cannot be ruled out. There are hurdles, though: every new score needs its replay, which anyone signed in can watch and report with **R3**, and the operator can remove scores and suspend players.

### Known limitations

- Render resolutions above 1280x720 can drop below 60 FPS on the Steam Deck.
- Linux has only been tested on the Steam Deck.
- Without your account key, only the server's operator can give you your account back, so keep the key (see Updating).
- Everything in [upstream's known limitations](https://github.com/saulob/geometry-wars-retro-evolved-2-recompiled/releases/tag/v0.6.1) applies as well.

### Reporting problems

Attach the newest `geometry_wars_retro_evolved_2_*.log` file from the `logs` folder, and for update problems also the log of the update helper, to an [issue](https://github.com/rauwman/geometry-wars-retro-evolved-2-online/issues).

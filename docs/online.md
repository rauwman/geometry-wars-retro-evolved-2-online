# Global leaderboard and friends (online names)

The port can send each player's best scores to a global leaderboard, and shows you where you stand among all players
and among your friends. It is optional: without an online name the game stays fully offline, as before.

## For players

1. Open the launcher's **Online** page.
2. Type the name you want. The launcher asks the server while you type and tells you if the name is taken.
3. Press **Create online name**. The name is stored in `user_data\launcher\settings.toml`; the private account key is stored in its own file, `user_data\launcher\online_account.key`.

There is no invite and no server address to enter: the server comes with the game. From then on, every new best score
is uploaded in the background, together with its replay, when a game ends. If the server cannot be reached, the upload
is retried with growing pauses; nothing slows the game down. **Sign out** stops uploading on this PC (the name stays
reserved on the server).

Names are unique and final: a name cannot be changed. For another name, create a new account.

### The Online page

Your player card with your overall rank, and three tabs: **Leaderboard** (your records, your friends or everyone),
**Friends** and **Account**.

### Replays and player cards

When you are signed in and beat your best of a mode on this PC, the run is recorded and uploaded. A score counts on the
global leaderboard only together with its replay. Nothing is recorded with the frame rate set to 30 or Unlimited.
If the server does not accept a score, the game says so for a few seconds at the bottom left, once per score. *Please
update the game* means that your version is too old for the leaderboard.

On a leaderboard in the game:

- **Y** on a row watches that run; **B** stops it. After watching someone else's replay to the end, **R3** reports it.
- **A** on a row opens the player's card: when they joined, their overall rank and records, their replays, and adding or
  removing them as a friend.

### One save per account

Each online account keeps its own scores, unlocked modes and achievements on this PC. The first account that signs in
takes over what the installation already had; further accounts start empty.

Unlocked modes, progress towards them and achievements (with the day you unlocked them) are also kept on the server, for
this account only: other players do not see them. They are uploaded in the background and never slow the game down. When
you sign in on another PC or after a reinstall, the game adds what is missing there. Modes and achievements are only ever
added, never taken away. Launcher settings are not uploaded.

Keep `online_account.key` private: it is the key to your account. Older versions kept the key in `settings.toml`; the first start of this version moves it into its own file. Reset to defaults leaves the account alone.

### Friends

Friends need everyone's consent. Anybody can ask you, but nobody becomes your friend without your answer, and nobody sees your friends list.

- Enter a friend's **name** under **Add a friend** and press **Send request**. Your friend sees it under **Requests** on
  their Online page and presses **Accept** or **Decline**. Only after they accept do you see each other on the Friends board.
- If you both ask each other, you are friends at once.
- A declined request is not announced to the sender, and the same player cannot send it again and again.
- **Take back** withdraws a request you sent; **Remove** ends a friendship (it asks once more).
- New friends appear in the game the next time the game starts.

### Delete my account

**Delete account** removes your name, your scores, your replays, your unlocked modes and achievements and your friendships from the server for good. Scores stored on this PC
stay. If you only want to stop uploading, use **Sign out**.

### Getting your name back after a reinstall

Your name belongs to a private account key that lives in `online_account.key`, next to the game's settings. Before you delete or reinstall the game,
open the Online page and press **Copy account key**; keep the key somewhere private (a password manager). In the new
installation, paste the key under **Restore** and press **Restore account**. You keep
your name, and your scores, unlocked modes and achievements come back when you sign in. **Restore from server** on the
Account tab replaces the scores on this PC with the ones from the server and adds missing modes and achievements; the old
files are backed up first.

Lost the key? Ask the person who runs the server for a new one; the old key then stops working.

### Only games played online count

Only games you finish while signed in are uploaded. Scores from offline play and from before the account existed never
reach the server. A score set without a connection is uploaded with its replay later. A new account, or one made again
after deleting the old one, starts empty on the server.

## For the person who runs the server

The server is not part of this repository. Its address, `https://gw2.rauwman.org`, is built into the launcher
(`kDefaultOnlineUrl` in `src/launcher_settings.h`). To use another server, for example a test copy on `localhost`, put
`gw2_online_url = "https://host"` into `user_data\launcher\settings.toml`. Plain `http://` is accepted only for `localhost`
and private network addresses, for testing.

Version 1.0.0 talked to a private server and needed an invite code. Its accounts were copied to the new server, so those
players keep their name, their scores and their account key. The old `gw2_online_invite` line in `settings.toml` is removed at the start.

## On Linux and Steam Deck

The Linux build talks to the server through the system `libcurl.so.4` (loaded when needed, so the game starts without it). A Steam Deck and most distributions have it; otherwise install your distribution's libcurl package. The Online page works as on Windows, and the Paste and Copy buttons use the system clipboard. In Gaming Mode the Steam Deck has no keyboard shortcut for pasting into the launcher, so use the buttons.

## What the game shows

- **Leaderboards:** the game's own leaderboard screens.
  - **Overall** is the global board, ranked per mode.
  - **My score** shows you with the players just above and below you, wherever you rank.
  - **Friends** shows you and your accepted friends, ranked among themselves.
  The boards come from the server in the background (at start, when a leaderboard is opened, after each upload and
  every 30 seconds); the screen never waits for the network. Without a connection the game shows your own scores, as
  offline. The game asks for its friends once, when it starts, so a new friend appears after the next start.
- **Your name:** the name shown under the menus, on the Multiplayer screen for player 1 and in the leaderboards is your online name. With an online account it replaces the **Player 1** name of the launcher's Options; signed out, that setting applies again. The other players' names are not touched. This replaces the
  runtime's fixed profile name "User" in memory only. The runtime keeps the game's progress in a folder named after the
  profile, which is why each account has its own (see **One save per account**).
- **Your own row** shows the better of the server's score and your best from games finished online in this run, so a new
  score appears at once, before the upload has finished. Scores from offline play are not shown there.

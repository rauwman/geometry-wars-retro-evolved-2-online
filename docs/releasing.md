# Making a release

A release is a ZIP built on your PC and attached to a GitHub release by hand. Nothing is published automatically.

1. Set the version in `CMakeLists.txt`. This project's own version is `set(GW2_MOD_VERSION "x.y.z")`: it is the version of the
   release (tag `vx.y.z`, ZIP `VectorEvolved-vx.y.z-windows-x64.zip`) and the one the launcher's self-update
   compares, so it must go up with every release and the release must not be a prerelease. The version of saulob's port
   this project is based on stays in `project(... VERSION a.b.c ...)`; take it over when you merge a newer one, and say it in
   the release notes ("based on va.b.c of saulob's port"). Write `.github/release-notes-vx.y.z.md`. Commit both.
2. Make sure the build output holds the default configuration. The leaderboard server is built into the program, so the
   configuration file names no server address; `package-release.ps1` refuses to package a build that does:

   ```powershell
   Copy-Item config\geometry_wars_retro_evolved_2.toml build-release\ -Force
   .\tools\package-release.ps1 -OnlineUrl https://gw2.rauwman.org
   ```

   The server address is built in only when a package names it (`-OnlineUrl`, or the environment variable
   `GW2_ONLINE_URL`); the script stops without one, and `-Offline` makes a package without a server. A build from the
   source has no server built in and stays offline, so a fork does not send scores and accounts to this server by
   accident. A fork that wants a leaderboard runs its own server and names that one here.
   The Linux package takes the same address: `tools/package-linux.sh --online-url https://gw2.rauwman.org`.

   A release for this server also needs the maintainer's release key in the environment variable `GW2_RELEASE_KEY`
   (for the Linux package from Windows: `$env:WSLENV = 'GW2_RELEASE_KEY'`). A fork with its own server packages with
   `-Unsigned` (`--unsigned` on Linux).

   This builds `build-release\` and writes `dist\VectorEvolved-vx.y.z-windows-x64.zip` and its `.sha256` file.
   Both package scripts also write a second copy under the name used up to v1.6.4 (`GeometryWarsRetroEvolved2-v...zip`,
   `GeometryWarsRetroEvolved2Recompiled-v...AppImage`). Attach these too: older versions look for exactly these names.
   Open the ZIP once and check that `geometry_wars_retro_evolved_2.toml` has an empty `gw2_online_url` value.
3. Scan the ZIP, the `.tar.gz` and the AppImage with Defender and VirusTotal before you publish them.
4. Tag and publish:

   ```powershell
   git tag -a vx.y.z -m "vx.y.z"
   git push origin vx.y.z
   ```

   On GitHub: **Releases** > **Draft a new release**, choose the tag, paste the release notes, attach the ZIP and the
   `.sha256` file, publish.
   With the GitHub CLI: `gh release create vx.y.z dist\VectorEvolved-vx.y.z-windows-x64.zip dist\VectorEvolved-vx.y.z-windows-x64.sha256 --notes-file .github\release-notes-vx.y.z.md --title "vx.y.z"`.
## Getting new versions

Players download the new ZIP from the **Releases** page and extract it over their old folder (`user_data` and `game`
stay). **Watch** > **Custom** > **Releases** on the repository page, or the feed
`https://github.com/<owner>/<repo>/releases.atom`, tells them when one is out.

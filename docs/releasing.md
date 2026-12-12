# Making a release

A release is a ZIP built on your PC and attached to a GitHub release by hand. Nothing is published automatically.

1. Set the version in `CMakeLists.txt`. This project's own version is `set(GW2_MOD_VERSION "x.y.z")`: it is the version of the
   release (tag `vx.y.z`, ZIP `GeometryWarsRetroEvolved2-vx.y.z-windows-x64.zip`) and the one the launcher's self-update
   compares, so it must go up with every release and the release must not be a prerelease. The version of saulob's port
   this project is based on stays in `project(... VERSION a.b.c ...)`; take it over when you merge a newer one, and say it in
   the release notes ("based on va.b.c of saulob's port"). Write `.github/release-notes-vx.y.z.md`. Commit both.
2. Make sure the build output holds the default configuration. The leaderboard server is built into the program, so the
   configuration file names no server address; `package-release.ps1` refuses to package a build that does:

   ```powershell
   Copy-Item config\geometry_wars_retro_evolved_2.toml build-release\ -Force
   .\tools\test.ps1
   .\tools\package-release.ps1
   ```

   This builds `build-release\` and writes `dist\GeometryWarsRetroEvolved2-vx.y.z-windows-x64.zip` and its `.sha256` file.
   Open the ZIP once and check that `geometry_wars_retro_evolved_2.toml` has an empty `gw2_online_url` value.
3. Scan the files with Defender and VirusTotal (it asks for the VirusTotal API key once and keeps it, encrypted, in `.dev\vt-api-key.dat`; `-ForgetKey` removes it):

   ```powershell
   .\tools\scan-release.ps1
   ```

   It takes the ZIP, the `.tar.gz` and the AppImage of the current version from `dist\` and prints the counts and the report
   links. Defender's custom scan may need an elevated PowerShell; `-SkipDefender` leaves it out.
4. Tag and publish:

   ```powershell
   git tag -a vx.y.z -m "vx.y.z"
   git push origin vx.y.z
   ```

   On GitHub: **Releases** > **Draft a new release**, choose the tag, paste the release notes, attach the ZIP and the
   `.sha256` file, publish.
   With the GitHub CLI: `gh release create vx.y.z dist\GeometryWarsRetroEvolved2-vx.y.z-windows-x64.zip dist\GeometryWarsRetroEvolved2-vx.y.z-windows-x64.sha256 --notes-file .github\release-notes-vx.y.z.md --title "vx.y.z"`.
## Getting new versions

Players download the new ZIP from the **Releases** page and extract it over their old folder (`user_data` and `game`
stay). **Watch** > **Custom** > **Releases** on the repository page, or the feed
`https://github.com/<owner>/<repo>/releases.atom`, tells them when one is out.

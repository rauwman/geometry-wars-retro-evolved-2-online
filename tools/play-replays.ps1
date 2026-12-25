# Plays recorded rounds as fast as possible and checks that each reaches the same score and game state as its recording.
# The windows are small, silent and stay behind the others. Exit code 0: all the same.
param(
    [Parameter(Mandatory)] [string]$Replays,      # a .gw2r file or a folder with some
    [ValidateSet('Release', 'RelWithDebInfo', 'Debug')] [string]$Config = 'Release',
    [ValidateSet('vulkan', 'd3d12')] [string]$Driver = 'vulkan',
    [int]$Parallel = 4,
    [int]$LimitSeconds = 240,
    [int]$PicturesPerStep = 1,   # above 1: draws in-between pictures, which must not change the game
    [int]$StepsPerPicture = 1    # above 1: draws only some of the steps, as on a slow machine
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = "$root\out\build\win-amd64\$Config\vector_evolved.exe"
if (-not (Test-Path $exe)) { throw "Not built: $exe" }
Add-Type -Namespace Native -Name Window -MemberDefinition @'
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct StartupInfo {
  public int cb; public string reserved, desktop, title; public int x, y, w, h, cx, cy, fill, flags;
  public short show, reserved2; public IntPtr reserved3, input, output, error; }
[StructLayout(LayoutKind.Sequential)] public struct ProcessInfo { public IntPtr process, thread; public int pid, tid; }
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateProcessW(string name,
  System.Text.StringBuilder command, IntPtr a, IntPtr b, bool inherit, int flags, IntPtr env, string dir, ref StartupInfo s, out ProcessInfo p);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int w, int h, uint flags);
// Shows the window without giving it the focus.
public static int Start(string command, string dir) {
  var s = new StartupInfo(); s.cb = Marshal.SizeOf(typeof(StartupInfo)); s.flags = 1; s.show = 4; ProcessInfo p;
  return CreateProcessW(null, new System.Text.StringBuilder(command), IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, dir, ref s, out p) ? p.pid : 0; }
'@
$files = @(Get-ChildItem $Replays -Filter *.gw2r | Sort-Object Length -Descending)
if (-not $files) { throw "No .gw2r files in $Replays" }
# The game code is made once for all runs.
& $exe --setup "--title.game_root=$root\assets" "--app.user_root=$root\out\user" "--game.code_root=$root\out\game-code" | Out-Null
if ($LASTEXITCODE) { throw 'The game code could not be made' }
$env:GW2_TEST_PICTURES_PER_STEP = $PicturesPerStep
$env:GW2_TEST_STEPS_PER_PICTURE = $StepsPerPicture
$waiting = New-Object System.Collections.Queue (, $files)
$running = @()
$failed = 0
while ($waiting.Count -or $running.Count) {
    while ($waiting.Count -and $running.Count -lt $Parallel) {
        $file = $waiting.Dequeue()
        $dir = "$root\test-runs\$Driver-$PicturesPerStep-$StepsPerPicture\$($file.BaseName)"
        if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
        New-Item -ItemType Directory -Force $dir | Out-Null
        $env:GW2_REPLAY_VIEWTEST = $file.FullName
        $env:GW2_REPLAY_VERIFY = "$dir\result.json"
        $id = [Native.Window]::Start("`"$exe`" `"--title.game_root=$root\assets`" --game.launcher=false --gpu.driver=$Driver --apu.mute=true " +
            "--ui.fullscreen=false --ui.window_width=640 --ui.window_height=360 " +
            "`"--game.code_root=$root\out\game-code`" `"--app.user_root=$dir\user`" `"--app.log_root=$dir\logs`" `"--app.config_file=$dir\config.toml`"", $root)
        $running += [pscustomobject]@{ Name = $file.BaseName; Dir = $dir; Process = Get-Process -Id $id; Clock = [Diagnostics.Stopwatch]::StartNew(); Behind = $false }
    }
    Start-Sleep -Milliseconds 200
    foreach ($run in @($running)) {
        $run.Process.Refresh()
        if (-not $run.Behind -and -not $run.Process.HasExited -and $run.Process.MainWindowHandle -ne 0) {
            [void][Native.Window]::SetWindowPos($run.Process.MainWindowHandle, [IntPtr]1, 0, 0, 0, 0, 0x13)
            $run.Behind = $true
        }
        if (-not $run.Process.HasExited -and $run.Clock.Elapsed.TotalSeconds -lt $LimitSeconds) { continue }
        if (-not $run.Process.HasExited) { Stop-Process -Id $run.Process.Id -Force }
        $running = @($running | Where-Object { $_ -ne $run })
        $result = if (Test-Path "$($run.Dir)\result.json") { Get-Content "$($run.Dir)\result.json" -Raw | ConvertFrom-Json }
        if ($result -and $result.status -eq 'match') { $word = 'same' } else { $word = 'DIFFERENT'; $failed++ }
        $detail = if ($result) { "$($result.status), score $($result.reached_score) of $($result.header_score), first different step $($result.diverged_step)" } else { "no result, see $($run.Dir)\logs" }
        '{0,-9} {1} ({2} steps, {3:n0} s): {4}' -f $word, $run.Name, $result.steps, $run.Clock.Elapsed.TotalSeconds, $detail
    }
}
Remove-Item Env:GW2_REPLAY_VIEWTEST, Env:GW2_REPLAY_VERIFY, Env:GW2_TEST_PICTURES_PER_STEP, Env:GW2_TEST_STEPS_PER_PICTURE -ErrorAction SilentlyContinue
"$($files.Count - $failed) of $($files.Count) the same"
exit [int]($failed -gt 0)

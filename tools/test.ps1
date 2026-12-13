<#
.SYNOPSIS
  Builds and runs tests\live_tests.cpp (the local stats store and the guest-buffer helpers behind the offline Live
  services), tests\options_menu_tests.cpp (the in-game Options menu's L3 + R3 combo detector, choice stepping and
  achievement columns),
  tests\launcher_tests.cpp (game-file validation, package reading and safe install, launcher settings,
  the window fit and the achievement summary), tests\launcher_settings_tests.cpp (the settings model, the PLAY gate,
  the Display, Graphics and Gameplay options), tests\graphics_adapter_tests.cpp (the Graphics card values and
  the adapter order), tests\aspect_ratio_tests.cpp (the Aspect Ratio table, canvas, window sizes and the retired
  Letterbox setting), tests\window_host_tests.cpp (the window title, the frame-rate
  format and the sampler), tests\online_tests.cpp (the leaderboard client, over a fake transport), tests\online_board_tests.cpp,
  tests\profile_name_tests.cpp, tests\profile_sync_tests.cpp and tests\user_data_tests.cpp (the portable user_data root and the move of the system
  folder into it), tests\update_tests.cpp and tests\update_helper_tests.cpp (the real trg-updater.exe run from a
  temporary folder, and again against the release CLANG64 build when build-updater.ps1 has made one), with Visual
  Studio's clang++, then checks that the release folder check refuses user data and
  saves (scratch folders only). No game files and no ReXGlue runtime are needed. The
  launcher tests need TRG Launcher: third_party\trg-launcher, or the folder named by GW2_TRG_LAUNCHER_DIR.

.EXAMPLE
  .\tools\test.ps1
#>
$ErrorActionPreference = 'Stop'

$Root = Split-Path $PSScriptRoot -Parent

# -DGW2_SRC_DIR="path" needs its quotes to reach clang: PowerShell 7.3 and later pass them as written, Windows
# PowerShell 5.1 and 7.0 to 7.2 strip them unless they are escaped.
$SrcDirPath = (Join-Path $Root 'src') -replace '\\', '/'
$SrcDirDefine = if ($PSVersionTable.PSVersion -ge [version]'7.3') { '-DGW2_SRC_DIR="' + $SrcDirPath + '"' } else { '-DGW2_SRC_DIR=\"' + $SrcDirPath + '\"' }
$OutDir = Join-Path $Root 'build\tests'
$Exe = Join-Path $OutDir 'live_tests.exe'
$OptionsMenuExe = Join-Path $OutDir 'options_menu_tests.exe'
$LauncherExe = Join-Path $OutDir 'launcher_tests.exe'
$SettingsExe = Join-Path $OutDir 'launcher_settings_tests.exe'
$WindowHostExe = Join-Path $OutDir 'window_host_tests.exe'
$FrameCounterExe = Join-Path $OutDir 'frame_counter_tests.exe'
$FrameLimiterExe = Join-Path $OutDir 'frame_limiter_tests.exe'
$PlacementExe = Join-Path $OutDir 'launcher_placement_tests.exe'
$UserDataExe = Join-Path $OutDir 'user_data_tests.exe'
$GameCodeExe = Join-Path $OutDir 'game_code_tests.exe'
$OnlineExe = Join-Path $OutDir 'online_tests.exe'
$OnlineBoardExe = Join-Path $OutDir 'online_board_tests.exe'
$ProfileNameExe = Join-Path $OutDir 'profile_name_tests.exe'
$ProfileSyncExe = Join-Path $OutDir 'profile_sync_tests.exe'
$AccountDataExe = Join-Path $OutDir 'account_data_tests.exe'
$SaveRestoreExe = Join-Path $OutDir 'save_restore_tests.exe'
$PlayerProfileExe = Join-Path $OutDir 'player_profile_tests.exe'
$ReplayFileExe = Join-Path $OutDir 'replay_file_tests.exe'
$ReplayUploadExe = Join-Path $OutDir 'replay_upload_tests.exe'
$AdapterExe = Join-Path $OutDir 'graphics_adapter_tests.exe'
$AspectExe = Join-Path $OutDir 'aspect_ratio_tests.exe'
$UpdateExe = Join-Path $OutDir 'update_tests.exe'
$UpdaterExe = Join-Path $OutDir 'trg-updater.exe'
# PowerShell before 7.3 drops the quotes of a native argument, so they are escaped there.
$UpdaterExePath = $UpdaterExe -replace '\\', '/'
$UpdaterExeDefine = if ($PSVersionTable.PSVersion -ge [version]'7.3') { '-DGW2_UPDATER_EXE="' + $UpdaterExePath + '"' } else { '-DGW2_UPDATER_EXE=\"' + $UpdaterExePath + '\"' }
$UpdateHelperExe = Join-Path $OutDir 'update_helper_tests.exe'
$ReleaseUpdater = Join-Path $Root 'build-release\trg-updater-clang64\trg-updater.exe'

$cmake = Get-Content (Join-Path $Root 'CMakeLists.txt') -Raw
if ($cmake -notmatch '(?s)add_executable\(trg-updater WIN32\s+([^)]*)\)') { throw 'The trg-updater target was not found in CMakeLists.txt' }
$UpdaterSources = @($Matches[1] -split '\s+' | Where-Object { $_ } | ForEach-Object { Join-Path $Root $_ })

$TrgDir = Join-Path $Root 'third_party\trg-launcher'
if (-not (Test-Path (Join-Path $TrgDir 'src\settings.cpp'))) {
    throw 'TRG Launcher not found: run `git submodule update --init third_party/trg-launcher`'
}

$Vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $Vswhere)) { throw 'Visual Studio Installer (vswhere.exe) not found' }
$VsRoot = & $Vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath
if (-not $VsRoot) { throw 'Visual Studio with the C++ x64 tools and C++ Clang tools is required' }
$VsDevCmd = Join-Path $VsRoot 'Common7\Tools\VsDevCmd.bat'
$ClangXX = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin\clang++.exe'
$Clang = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin\clang.exe'
foreach ($tool in @($VsDevCmd, $ClangXX, $Clang)) {
    if (-not (Test-Path $tool)) { throw "Required tool not found: $tool" }
}

$SavedEnv = [Environment]::GetEnvironmentVariables()
try {
    # Keep MSYS2's gcc out of the build.
    $env:PATH = (($env:PATH -split ';') | Where-Object { $_ -and $_ -notmatch '\\msys64\\' -and $_ -notmatch '^C:\\msys64' }) -join ';'
    $vsEnv = cmd.exe /c "`"$VsDevCmd`" -arch=x64 -host_arch=x64 -no_logo >nul && set"
    foreach ($line in $vsEnv) {
        if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "Env:$($Matches[1])" -Value $Matches[2] }
    }

    New-Item -ItemType Directory -Force $OutDir | Out-Null
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\live_tests.cpp') (Join-Path $Root 'src\local_stats.cpp') (Join-Path $Root 'src\live_stats.cpp') `
        -o $Exe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\options_menu_tests.cpp') -o $OptionsMenuExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') -I (Join-Path $Root 'tools\rexglue\win-amd64\include') -I (Join-Path $TrgDir 'include') `
        (Join-Path $Root 'tests\launcher_tests.cpp') (Join-Path $Root 'src\game_files.cpp') `
        (Join-Path $Root 'src\stfs.cpp') (Join-Path $Root 'src\launcher_achievements.cpp') `
        -lbcrypt -o $LauncherExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        -isystem (Join-Path $Root 'tools\rexglue\win-amd64\include') `
        $SrcDirDefine `
        (Join-Path $Root 'tests\window_host_tests.cpp') -o $WindowHostExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\frame_counter_tests.cpp') -o $FrameCounterExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\frame_limiter_tests.cpp') (Join-Path $Root 'src\frame_wait.cpp') -o $FrameLimiterExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -D_SILENCE_ALL_CXX20_DEPRECATION_WARNINGS `
        -I (Join-Path $Root 'src') -isystem (Join-Path $Root 'tools\rexglue\win-amd64\include') -I (Join-Path $TrgDir 'include') `
        (Join-Path $Root 'tests\launcher_placement_tests.cpp') -o $PlacementExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -D_SILENCE_ALL_CXX20_DEPRECATION_WARNINGS `
        -I (Join-Path $Root 'src') -isystem (Join-Path $Root 'tools\rexglue\win-amd64\include') -I (Join-Path $TrgDir 'include') `
        (Join-Path $Root 'tests\launcher_settings_tests.cpp') (Join-Path $Root 'src\launcher_settings.cpp') `
        (Join-Path $Root 'src\launcher_options.cpp') `
        (Join-Path $TrgDir 'src\settings.cpp') (Join-Path $TrgDir 'src\platform.cpp') `
        -lshell32 -lole32 -lcomdlg32 -lwinmm -luser32 -o $SettingsExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -D_SILENCE_ALL_CXX20_DEPRECATION_WARNINGS `
        -I (Join-Path $Root 'src') -isystem (Join-Path $Root 'tools\rexglue\win-amd64\include') -I (Join-Path $TrgDir 'include') `
        (Join-Path $Root 'tests\user_data_tests.cpp') (Join-Path $Root 'src\user_data.cpp') -o $UserDataExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') (Join-Path $Root 'tests\game_code_tests.cpp') `
        (Join-Path $Root 'src\game_code.cpp') (Join-Path $Root 'src\updater\sha256.cpp') `
        (Join-Path $Root 'src\updater\update_paths.cpp') -o $GameCodeExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\online_tests.cpp') (Join-Path $Root 'src\online_client.cpp') -o $OnlineExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\online_board_tests.cpp') (Join-Path $Root 'src\online_board.cpp') `
        (Join-Path $Root 'src\online_client.cpp') (Join-Path $Root 'src\live_stats.cpp') `
        (Join-Path $Root 'src\local_stats.cpp') -o $OnlineBoardExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\profile_name_tests.cpp') -o $ProfileNameExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\profile_sync_tests.cpp') -o $ProfileSyncExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\account_data_tests.cpp') -o $AccountDataExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\save_restore_tests.cpp') (Join-Path $Root 'src\save_restore.cpp') `
        (Join-Path $Root 'src\local_stats.cpp') -o $SaveRestoreExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\player_profile_tests.cpp') (Join-Path $Root 'src\player_profile.cpp') `
        (Join-Path $Root 'src\online_board.cpp') (Join-Path $Root 'src\online_client.cpp') `
        (Join-Path $Root 'src\live_stats.cpp') (Join-Path $Root 'src\local_stats.cpp') -o $PlayerProfileExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\graphics_adapter_tests.cpp') (Join-Path $Root 'src\graphics_adapters.cpp') `
        -ladvapi32 -ldxgi -ld3d12 -o $AdapterExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\aspect_ratio_tests.cpp') -o $AspectExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $Clang -std=c11 -O1 -c (Join-Path $Root 'src\updater\third_party\miniz\miniz.c') -o (Join-Path $OutDir 'miniz.obj')
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\replay_file_tests.cpp') (Join-Path $Root 'src\replay_file.cpp') (Join-Path $OutDir 'miniz.obj') -o $ReplayFileExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        (Join-Path $Root 'tests\replay_upload_tests.cpp') (Join-Path $Root 'src\replay_upload.cpp') (Join-Path $Root 'src\replay_file.cpp') `
        (Join-Path $Root 'src\online_client.cpp') (Join-Path $OutDir 'miniz.obj') -o $ReplayUploadExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') `
        $SrcDirDefine `
        (Join-Path $Root 'tests\update_tests.cpp') `
        (Join-Path $Root 'src\updater\github_release.cpp') (Join-Path $Root 'src\updater\install_transaction.cpp') `
        (Join-Path $Root 'src\updater\json.cpp') (Join-Path $Root 'src\updater\sha256.cpp') `
        (Join-Path $Root 'src\updater\update_job.cpp') (Join-Path $Root 'src\updater\update_paths.cpp') `
        (Join-Path $Root 'src\updater\update_platform.cpp') (Join-Path $Root 'src\updater\update_zip.cpp') `
        (Join-Path $Root 'src\updater\version.cpp') (Join-Path $OutDir 'miniz.obj') `
        -lshell32 -o $UpdateExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    & $ClangXX -std=c++23 -O1 -Wall -Wextra -I (Join-Path $Root 'src') @UpdaterSources `
        -lshell32 '-Wl,/subsystem:windows' -o $UpdaterExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
    # The helper test is also the program the helper restarts, which the helper starts without a console.
    & $ClangXX -std=c++23 -O1 -Wall -Wextra `
        $UpdaterExeDefine `
        (Join-Path $Root 'tests\update_helper_tests.cpp') `
        -lshell32 '-Wl,/subsystem:windows' '-Wl,/entry:mainCRTStartup' -o $UpdateHelperExe
    if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
} finally {
    foreach ($name in @([Environment]::GetEnvironmentVariables().Keys)) {
        if (-not $SavedEnv.Contains($name)) { Remove-Item "Env:$name" }
    }
    foreach ($name in $SavedEnv.Keys) { Set-Item "Env:$name" $SavedEnv[$name] }
}

& $Exe
if ($LASTEXITCODE) { throw "Tests failed ($LASTEXITCODE)" }
& $OptionsMenuExe
if ($LASTEXITCODE) { throw "Options menu rule tests failed ($LASTEXITCODE)" }
& $LauncherExe
if ($LASTEXITCODE) { throw "Launcher tests failed ($LASTEXITCODE)" }
& $WindowHostExe
if ($LASTEXITCODE) { throw "Window title tests failed ($LASTEXITCODE)" }
& $FrameCounterExe
if ($LASTEXITCODE) { throw "Frame counter tests failed ($LASTEXITCODE)" }
& $FrameLimiterExe
if ($LASTEXITCODE) { throw "Frame limiter tests failed ($LASTEXITCODE)" }
& $PlacementExe
if ($LASTEXITCODE) { throw "Launcher placement tests failed ($LASTEXITCODE)" }
& $SettingsExe
if ($LASTEXITCODE) { throw "Launcher settings tests failed ($LASTEXITCODE)" }
& $UserDataExe
if ($LASTEXITCODE) { throw "User data tests failed ($LASTEXITCODE)" }
& $GameCodeExe
if ($LASTEXITCODE) { throw "Game code tests failed ($LASTEXITCODE)" }
& $OnlineExe
if ($LASTEXITCODE) { throw "Online tests failed ($LASTEXITCODE)" }
& $OnlineBoardExe
if ($LASTEXITCODE) { throw "Online board tests failed ($LASTEXITCODE)" }
& $ProfileNameExe
if ($LASTEXITCODE) { throw "Profile name tests failed ($LASTEXITCODE)" }
& $ProfileSyncExe
if ($LASTEXITCODE) { throw "Profile sync tests failed ($LASTEXITCODE)" }
& $AccountDataExe
if ($LASTEXITCODE) { throw "Account data tests failed ($LASTEXITCODE)" }
& $SaveRestoreExe
if ($LASTEXITCODE) { throw "Save restore tests failed ($LASTEXITCODE)" }
& $PlayerProfileExe
if ($LASTEXITCODE) { throw "Player profile tests failed ($LASTEXITCODE)" }
& $ReplayFileExe
if ($LASTEXITCODE) { throw "Replay file tests failed ($LASTEXITCODE)" }
& $ReplayUploadExe
if ($LASTEXITCODE) { throw "Replay upload tests failed ($LASTEXITCODE)" }
& $AdapterExe
if ($LASTEXITCODE) { throw "Graphics card tests failed ($LASTEXITCODE)" }
& $AspectExe
if ($LASTEXITCODE) { throw "Aspect ratio tests failed ($LASTEXITCODE)" }
& $UpdateExe
if ($LASTEXITCODE) { throw "Updater tests failed ($LASTEXITCODE)" }
# Piped, so PowerShell waits for the windowless test and shows its output.
Write-Host 'update helper'
& $UpdateHelperExe | Out-Host
if ($LASTEXITCODE) { throw "Updater helper tests failed ($LASTEXITCODE)" }
if (Test-Path -LiteralPath $ReleaseUpdater) {
    Write-Host "update helper (release CLANG64 build: $ReleaseUpdater)"
    & $UpdateHelperExe $ReleaseUpdater | Out-Host
    if ($LASTEXITCODE) { throw "Updater helper tests failed against the release CLANG64 build ($LASTEXITCODE)" }
}

# The release check accepts a fresh extraction and refuses user data, migration leftovers, saves, logs, game files,
# symbols, updater leftovers, debugging tools and development markers.
$ReleaseCheck = Join-Path $PSScriptRoot 'package-release.ps1'
$StageRoot = Join-Path $OutDir 'release_check'
$ReleaseCases = [ordered]@{
    'fresh extraction'    = $null
    'empty user_data'     = 'user_data\'
    'profile'             = 'user_data\584108FF\profile\User\63E83FFF'
    'scores'              = 'user_data\584108FF\live\stats.toml'
    'achievements'        = 'user_data\achievements\584108FF.toml'
    'launcher settings'   = 'user_data\launcher\settings.toml'
    'cache'               = 'cache\shaders\a.bin'
    'migration leftover'  = 'user_data.migrating\'
    'log'                 = 'logs\geometry_wars_retro_evolved_2_001.log'
    'game file'           = 'game\default.xex'
    'updater pdb'         = 'trg-updater.pdb'
    'debug file'          = 'trg-updater.debug'
    'updater workspace'   = 'trg-update-1234-5678\job.txt'
    'renderdoc'           = 'renderdoc.dll'
    'vulkan layer'        = 'VkLayer_test.json'
    'vulkan loader'       = 'vulkan-1.dll'
    'Xbox package'        = 'rexruntime.dll'
    'Xbox executable'     = 'rexgpu-xenos.dll'
    'DEBUG_SAULO marker'  = 'README.txt'
    'game module'         = 'compiler\gw2_game.dll'
    'translated source'   = 'compiler\module\include\rex\geometry_wars_retro_evolved_2_recomp.0.cpp'
    'translated code'     = 'geometry_wars_retro_evolved_2.exe'
    'other compiler file' = 'compiler\notes.txt'
    'repository path'     = 'geometry_wars_retro_evolved_2.toml'
    'user profile path'   = 'geometry_wars_retro_evolved_2.toml'
}
# The function table of a program that holds the translated game: a guest address and a pointer for each function.
$FunctionTable = New-Object byte[] (16 * 300)
for ($i = 0; $i -lt 300; $i++) { [BitConverter]::GetBytes([long](0x82030010L + 16 * $i)).CopyTo($FunctionTable, 16 * $i) }
$ReleaseContent = @{
    'translated code'    = $FunctionTable
    'Xbox package'       = 'LIVE'
    'Xbox executable'    = 'XEX2'
    'DEBUG_SAULO marker' = 'DEBUG_SAULO'
    'repository path'    = "cache_root = '$Root'"
    'user profile path'  = "cache_root = '$env:USERPROFILE'"
}
Write-Host 'release check'
$releaseFailures = 0
foreach ($case in $ReleaseCases.Keys) {
    $stage = Join-Path $StageRoot ($case -replace '\W', '_')
    New-Item -ItemType Directory -Force (Join-Path $stage 'licenses') | Out-Null
    foreach ($leaf in 'geometry_wars_retro_evolved_2.exe', 'trg-updater.exe', 'rexglue.exe', 'rexruntime.dll', 'rexgpu-xenos.dll', 'geometry_wars_retro_evolved_2.toml', 'README.txt', 'LICENSE', 'recomplauncher.json',
        'licenses\ReXGlue-LICENSE.txt', 'licenses\THIRD-PARTY-LICENSES.txt', 'licenses\LLVM-LICENSE.txt', 'assets\launcher\header-art.png',
        'compiler\gw2cc.exe', 'compiler\geometry_wars_retro_evolved_2_manifest.toml', 'compiler\config\overrides.toml',
        'compiler\config\discovered-functions.toml', 'compiler\module\gw2_module.cpp', 'compiler\module\gw2_module.h',
        'compiler\module\gw2_module_abi.h', 'compiler\module\gw2_hooks.inc', 'compiler\module\gw2_imports.inc', 'compiler\module\gw2_jump.S') {
        $file = Join-Path $stage $leaf
        New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
        Set-Content -LiteralPath $file -Value 'placeholder'
    }
    $extra = $ReleaseCases[$case]
    if ($extra) {
        $target = Join-Path $stage $extra
        if ($extra.EndsWith('\')) {
            New-Item -ItemType Directory -Force $target | Out-Null
        } else {
            New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
            $content = 'placeholder'
            if ($ReleaseContent.Contains($case)) { $content = $ReleaseContent[$case] }
            if ($content -is [byte[]]) { [IO.File]::WriteAllBytes($target, $content) } else { Set-Content -LiteralPath $target -Value $content -NoNewline }
        }
    }
    $global:LASTEXITCODE = 0
    & $ReleaseCheck -VerifyOnly $stage *> $null
    if (($LASTEXITCODE -eq 0) -ne ($null -eq $extra)) {
        Write-Host "  FAIL $case"
        $releaseFailures++
    }
}
Remove-Item -LiteralPath $StageRoot -Recurse -Force
Write-Host "$($ReleaseCases.Count) release check cases, $releaseFailures failures"
if ($releaseFailures) { throw 'Release check tests failed' }
$global:LASTEXITCODE = 0

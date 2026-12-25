# Builds the Windows package: out\package\VectorEvolved-v<version>-windows-x64.zip and its .sha256 file.
#   tools\package.ps1 [-OnlineUrl https://<leaderboard server>] [-Addition -test1]
# The release signature key comes from the environment variable GW2_RELEASE_KEY and is optional.
param([string]$OnlineUrl = '', [string]$Addition = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$sdk = "$root\sdk\win-amd64"; $build = "$root\out\build\package-win-amd64"; $out = "$root\out\package"
if ($OnlineUrl -and $OnlineUrl -notmatch '^https://[^/]+$') { throw 'The server is https://<host>' }
if (-not (Select-String -LiteralPath "$sdk\bin\rexgpu-xenos-vulkan.dll" -Pattern 'gw2_native_call' -Quiet)) { throw 'The SDK has no renderer of ours: run tools\build-sdk.ps1 first' }
# The SDK here may be older than the changes in gpu\, and the package would silently miss them.
$newest = Get-ChildItem "$root\gpu" -Recurse -File | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newest.LastWriteTime -gt (Get-Item "$sdk\bin\rexgpu-xenos-vulkan.dll").LastWriteTime) { throw "The SDK is older than gpu\$($newest.Name): run tools\build-sdk.ps1 first" }
$version = (Select-String -LiteralPath "$root\CMakeLists.txt" -Pattern '^project\(vector_evolved VERSION ([0-9.]+)').Matches[0].Groups[1].Value + $Addition
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -property installationPath
$ErrorActionPreference = 'Continue'
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$ErrorActionPreference = 'Stop'
$env:PATH = "$vs\VC\Tools\Llvm\x64\bin;$env:PATH"

# Always from nothing, so neither a key nor a setting of an earlier build stays.
if (Test-Path $build) { Remove-Item $build -Recurse -Force }
$env:GW2_ONLINE_URL = $OnlineUrl
Push-Location $root
try {
    cmake --preset win-amd64 -B $build "-Drexglue_DIR=$($sdk -replace '\\', '/')/lib/cmake/rexglue" '-DCMAKE_CONFIGURATION_TYPES=Release' '-DCMAKE_DEFAULT_CONFIGS=Release' '-DCMAKE_DEFAULT_BUILD_TYPE=Release' "-DGW2_VERSION_ADDITION=$Addition" | Out-Host
    if ($LASTEXITCODE) { throw "cmake failed ($LASTEXITCODE)" }
    cmake --build $build --config Release | Out-Host
    if ($LASTEXITCODE) { throw "The build failed ($LASTEXITCODE)" }
} finally { Pop-Location; Remove-Item Env:GW2_ONLINE_URL -ErrorAction SilentlyContinue }

$name = "VectorEvolved-v$version-windows-x64"; $stage = "$out\$name"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force "$stage\licenses\ReXGlue-SDK" | Out-Null
Get-ChildItem "$build\Release" -File | Where-Object { $_.Extension -in '.exe', '.dll' } | Copy-Item -Destination $stage
Copy-Item "$build\Release\compiler" $stage -Recurse
Copy-Item "$root\recomplauncher.json", "$root\packaging\steam-background.jpg" $stage
# Microsoft's C++ runtime, which not every PC has. Its license allows shipping these files with a program.
$runtime = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object { [version]$_.Parent.Parent.Name } | Select-Object -Last 1
foreach ($file in 'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') { Copy-Item (Join-Path $runtime.FullName $file) $stage }

Copy-Item "$sdk\licenses\*" "$stage\licenses\ReXGlue-SDK" -Recurse
Copy-Item "$root\LICENSE", "$root\LICENSE-EXCEPTION.txt", "$root\packaging\licenses\LLVM-LICENSE.txt" "$stage\licenses"
Copy-Item "$root\third_party\miniz\LICENSE" "$stage\licenses\miniz-LICENSE.txt"
$system = '- The Microsoft Visual C++ runtime (msvcp140*.dll, vcruntime140*.dll), under the license terms of Visual Studio'
function Write-Text($From, $To) {
    $text = (Get-Content -LiteralPath $From -Raw).Replace('@VERSION@', $version).Replace('@PROGRAM@', 'vector_evolved.exe').Replace('@SYSTEM@', $system)
    [IO.File]::WriteAllText($To, ($text -replace "`r?`n", "`r`n"))
}
Write-Text "$root\packaging\README.txt" "$stage\README.txt"
Write-Text "$root\packaging\licenses\README.txt" "$stage\licenses\README.txt"

# Every DLL a program here loads is in the package or part of Windows.
$have = (Get-ChildItem $stage -Filter *.dll).Name
foreach ($file in Get-ChildItem $stage -File | Where-Object { $_.Extension -in '.exe', '.dll' }) {
    foreach ($line in (llvm-objdump -p $file.FullName | Select-String 'DLL Name: (.+)$')) {
        $dll = $line.Matches[0].Groups[1].Value.Trim()
        if ($dll -notin $have -and $dll -notlike 'api-ms-win-*' -and $dll -ne 'vector_evolved.exe' -and -not (Test-Path "$env:SystemRoot\System32\$dll")) { throw "$($file.Name) needs $dll" }
        if ($dll -match '^(msvcp|vcruntime|concrt)' -and $dll -notin $have) { throw "$($file.Name) needs $dll" }
    }
}
if (-not (Test-Path "$stage\geometry_wars_retro_evolved_2.exe")) { throw 'The updater of versions up to 1.6 needs geometry_wars_retro_evolved_2.exe' }
$game = Get-ChildItem $stage -Recurse -File | Where-Object { $_.Name -match '\.(xex|gw2r|key|pdb|log)$' -or $_.Name -match '^gw2_game' }
if ($game) { throw "These files do not belong in a package: $($game.Name -join ', ')" }
# No path of this computer in a file: the folder this one is in, and the folder of the user.
$paths = foreach ($folder in (Split-Path $root -Parent), $env:USERPROFILE) { if ($folder.Length -gt 3) { [regex]::Escape($folder) -replace '\\\\', '[\\/]' } }
$found = Get-ChildItem $stage -Recurse -File | Where-Object { $paths -and (Select-String -LiteralPath $_.FullName -Pattern $paths -Quiet) }
if ($found) { throw "These files hold a path of this computer: $($found.Name -join ', ')" }

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = "$out\$name.zip"
if (Test-Path $zip) { Remove-Item $zip }
$archive = [IO.Compression.ZipFile]::Open($zip, 'Create')
try {
    foreach ($file in Get-ChildItem $stage -Recurse -File) {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $file.FullName.Substring($stage.Length + 1).Replace('\', '/'), 'Optimal')
    }
} finally { $archive.Dispose() }
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText("$out\$name.sha256", "$hash  $name.zip`n")
"{0}: {1:N1} MB" -f $zip, ((Get-Item $zip).Length / 1MB)

# Builds the program. It holds no code of the game and needs no game files; it makes that code when it first starts.
param([ValidateSet('Release', 'RelWithDebInfo', 'Debug')][string]$Config = 'Release',
    [string]$Sdk = '')  # another SDK build, by default sdk\win-amd64
$root = Split-Path $PSScriptRoot -Parent
$sdk = if ($Sdk) { $Sdk } else { Join-Path $root 'sdk\win-amd64' }
if (-not (Test-Path "$sdk\bin\rexglue.exe")) { throw 'No SDK: run tools\get-sdk.ps1 first' }
if (-not (Test-Path "$root\tools\game-compiler\win-amd64\gw2cc.exe")) { throw 'No game compiler: run tools\build-game-compiler.ps1 first' }
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -property installationPath
if (-not $vs) { throw 'Visual Studio was not found' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$env:PATH = "$vs\VC\Tools\Llvm\x64\bin;$env:PATH"
Push-Location $root
try {
    cmake --preset win-amd64 "-Drexglue_DIR=$($sdk -replace '\\', '/')/lib/cmake/rexglue" "-DCMAKE_CONFIGURATION_TYPES=$Config" "-DCMAKE_DEFAULT_CONFIGS=$Config" "-DCMAKE_DEFAULT_BUILD_TYPE=$Config"
    if ($LASTEXITCODE) { throw "cmake failed ($LASTEXITCODE)" }
    cmake --build --preset "win-amd64-$($Config.ToLower())"
    if ($LASTEXITCODE) { throw "The build failed ($LASTEXITCODE)" }
} finally { Pop-Location }
"Built out\build\win-amd64\$Config\vector_evolved.exe"

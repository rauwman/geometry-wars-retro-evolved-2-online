# Builds the ReXGlue SDK with our renderer into sdk\win-amd64: its source, the changes in gpu\sdk-changes and the
# files in gpu\. Needs about 10 GB of space and takes several minutes the first time.
param([string]$Source = '')  # the SDK's source, by default a clone in build-sdk\
$ErrorActionPreference = 'Stop'
$version = 'v0.15.0'
$commit = '0a5135fadf3befbf7782a7417cef68c730c5b443'
$root = Split-Path $PSScriptRoot -Parent
if (-not $Source) { $Source = Join-Path $root 'build-sdk\source' }
if (-not (Test-Path "$Source\CMakeLists.txt")) {
    git clone --depth 1 --branch $version --recurse-submodules --shallow-submodules https://github.com/rexglue/rexglue-sdk $Source
    if ($LASTEXITCODE) { throw 'The SDK could not be downloaded' }
}
if ((git -C $Source rev-parse HEAD) -ne $commit) { throw "$Source is not ReXGlue SDK $version" }
# Our earlier changes go, then the current ones are made.
git -C $Source checkout -- src include
if (-not $LASTEXITCODE) { git -C "$Source\thirdparty\sdl3" checkout -- src }
if ($LASTEXITCODE) { throw 'The SDK source could not be restored' }
foreach ($patch in Get-ChildItem "$root\gpu\sdk-changes\*.patch") {
    git -C $Source apply --ignore-whitespace $patch.FullName
    if ($LASTEXITCODE) { throw "$($patch.Name) does not fit" }
}
Copy-Item "$root\gpu\*.cpp", "$root\gpu\*.h" "$Source\src\gpu\xenos\vulkan\"

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -property installationPath
if (-not $vs) { throw 'Visual Studio was not found' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$env:PATH = "$vs\VC\Tools\Llvm\x64\bin;$env:PATH"
$install = "$root\sdk\win-amd64" -replace '\\', '/'
Push-Location $Source
try {
    # FFmpeg writes the paths of its source files into the library. The first flag is the preset's own.
    cmake --preset win-amd64 -DREXGLUE_BUILD_TESTS=OFF "-DCMAKE_C_FLAGS=-march=x86-64-v2 -ffile-prefix-map=$($Source -replace '\\', '/')=." '-DCMAKE_CONFIGURATION_TYPES=Release' '-DCMAKE_DEFAULT_CONFIGS=Release' '-DCMAKE_DEFAULT_BUILD_TYPE=Release' "-DCMAKE_INSTALL_PREFIX=$install"
    if ($LASTEXITCODE) { throw "cmake failed ($LASTEXITCODE)" }
    cmake --build out/build/win-amd64 --config Release
    if ($LASTEXITCODE) { throw "The build failed ($LASTEXITCODE)" }
    cmake --install out/build/win-amd64 --config Release | Out-Null
    if ($LASTEXITCODE) { throw "The SDK could not be installed ($LASTEXITCODE)" }
} finally { Pop-Location }
"ReXGlue SDK $version with our renderer is in sdk\win-amd64"

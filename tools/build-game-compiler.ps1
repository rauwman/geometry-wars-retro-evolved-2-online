<#
.SYNOPSIS
  Builds the small clang + lld that ships with the Windows package, from the official LLVM source. Local only.

.DESCRIPTION
  The package holds no game code: the launcher makes it on the player's computer from their default.xex, and needs a
  compiler for that. This downloads the pinned LLVM source (about 160 MB) once, builds one static program with the
  options in tools\game-compiler.cmake and writes it to <OutDir>\gw2cc.exe. Nothing is done when it is already there.

.EXAMPLE
  .\tools\build-game-compiler.ps1
  .\tools\build-game-compiler.ps1 -WorkDir D:\llvm
#>
param(
    [string]$WorkDir = 'build-game-compiler',             # source and build tree, relative to the repository root
    [string]$OutDir = 'tools\game-compiler\win-amd64'
)
$ErrorActionPreference = 'Stop'

$LlvmVersion = '22.1.3'
$LlvmSha256 = '2488C33A959EAFBA1C44F253E5BBE7AC958EB53FA626298A3A5F4B87373767CD'

$Root = Split-Path $PSScriptRoot -Parent
if (-not [IO.Path]::IsPathRooted($WorkDir)) { $WorkDir = Join-Path $Root $WorkDir }
if (-not [IO.Path]::IsPathRooted($OutDir)) { $OutDir = Join-Path $Root $OutDir }
$Options = Join-Path $PSScriptRoot 'game-compiler.cmake'
$Out = Join-Path $OutDir 'gw2cc.exe'
$StampFile = Join-Path $OutDir 'stamp.txt'
$Stamp = "llvm $LlvmVersion $LlvmSha256 options $((Get-FileHash $Options -Algorithm SHA256).Hash)"
if ((Test-Path $Out) -and (Test-Path (Join-Path $OutDir 'include\stddef.h')) -and (Test-Path $StampFile) -and ((Get-Content $StampFile -Raw).Trim() -eq $Stamp)) {
    Write-Host "Game compiler is up to date: $Out"
    return
}

$Vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$VsRoot = & $Vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath
if (-not $VsRoot) { throw 'Visual Studio with the C++ x64 tools and C++ Clang tools is required' }
$LlvmBin = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$CMake = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$Ninja = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$Python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $Python) { throw 'Python 3 is required to build LLVM' }

$Name = "llvm-project-$LlvmVersion.src"
$Archive = Join-Path $WorkDir "$Name.tar.xz"
$Source = Join-Path $WorkDir 'src'
$Build = Join-Path $WorkDir 'win'
New-Item -ItemType Directory -Force $WorkDir, $OutDir | Out-Null
if (-not (Test-Path $Archive)) {
    Write-Host "Downloading the LLVM $LlvmVersion source..."
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -UseBasicParsing -OutFile $Archive "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LlvmVersion/$Name.tar.xz"
}
if ((Get-FileHash $Archive -Algorithm SHA256).Hash -ne $LlvmSha256) { throw "$Archive is not the official LLVM $LlvmVersion source" }
if (-not (Test-Path (Join-Path $Source 'unpacked.txt'))) {
    if (Test-Path $Source) { Remove-Item -LiteralPath $Source -Recurse -Force }
    New-Item -ItemType Directory $Source | Out-Null
    # The test folders hold links and names Windows does not like, and nothing here needs them. tar reports the few
    # links of the Python tools it cannot make; the CMake configure below fails if anything that matters is missing.
    $ErrorActionPreference = 'Continue'
    & "$env:SystemRoot\System32\tar.exe" -xf $Archive -C $Source --strip-components=1 --exclude '*/test/*' --exclude '*/unittests/*' `
        "$Name/llvm" "$Name/clang" "$Name/lld" "$Name/cmake" "$Name/third-party" "$Name/libunwind" "$Name/LICENSE.TXT" 2>$null
    $ErrorActionPreference = 'Stop'
    if (-not (Test-Path (Join-Path $Source 'llvm\CMakeLists.txt'))) { throw 'Unpacking the LLVM source failed' }
    Set-Content -Path (Join-Path $Source 'unpacked.txt') -Value $LlvmVersion
}

$SavedEnv = [Environment]::GetEnvironmentVariables()
try {
    $env:PATH = (($env:PATH -split ';') | Where-Object { $_ -and $_ -notmatch '\\msys64\\' }) -join ';'
    foreach ($line in (cmd.exe /c "`"$(Join-Path $VsRoot 'Common7\Tools\VsDevCmd.bat')`" -arch=x64 -host_arch=x64 -no_logo >nul && set")) {
        if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "Env:$($Matches[1])" -Value $Matches[2] }
    }
    $clangCl = (Join-Path $LlvmBin 'clang-cl.exe') -replace '\\', '/'
    $sourceForward = $Source -replace '\\', '/'
    & $CMake -G Ninja -C $Options -S (Join-Path $Source 'llvm') -B $Build "-DCMAKE_MAKE_PROGRAM=$Ninja" `
        "-DCMAKE_C_COMPILER=$clangCl" "-DCMAKE_CXX_COMPILER=$clangCl" "-DCMAKE_LINKER=$(($LlvmBin -replace '\\', '/'))/lld-link.exe" `
        '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded' "-DPython3_EXECUTABLE=$Python" '-DCMAKE_INSTALL_PREFIX=C:/gw2cc' `
        "-DCMAKE_C_FLAGS=/clang:-ffile-prefix-map=$sourceForward=." "-DCMAKE_CXX_FLAGS=/clang:-ffile-prefix-map=$sourceForward=." `
        '-DCMAKE_EXE_LINKER_FLAGS=/OPT:REF /OPT:ICF'
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
    & $CMake --build $Build --target llvm-driver
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
} finally {
    foreach ($name in @([Environment]::GetEnvironmentVariables().Keys)) {
        if (-not $SavedEnv.Contains($name)) { Remove-Item "Env:$name" }
    }
    foreach ($name in $SavedEnv.Keys) { Set-Item "Env:$name" $SavedEnv[$name] }
}

Copy-Item (Join-Path $Build 'bin\llvm.exe') $Out
$Headers = Join-Path $OutDir 'include'
New-Item -ItemType Directory -Force $Headers | Out-Null
Copy-Item (Join-Path $Source 'clang\lib\Headers\*.h') $Headers
Set-Content -Path $StampFile -Value $Stamp
Write-Host ("  {0} ({1:N1} MB)" -f $Out, ((Get-Item $Out).Length / 1MB))

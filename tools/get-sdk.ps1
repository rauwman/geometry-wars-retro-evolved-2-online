# Downloads the ReXGlue SDK into sdk\win-amd64 and checks its SHA-256.
$ErrorActionPreference = 'Stop'
$version = '0.15.0'
$sha256 = '4e0677a3057a93f0f83dfd71ca0a084daa671329bef5b97e3e9d013215d277c0'
$root = Split-Path $PSScriptRoot -Parent
$target = Join-Path $root 'sdk\win-amd64'
if (Test-Path "$target\bin\rexglue.exe") { "The SDK is already in $target"; return }
$zip = Join-Path $root "sdk\rexglue-sdk-$version-win-amd64.zip"
New-Item -ItemType Directory -Force (Split-Path $zip) | Out-Null
if (-not (Test-Path $zip)) {
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest "https://github.com/rexglue/rexglue-sdk/releases/download/v$version/rexglue-sdk-$version-win-amd64.zip" -OutFile $zip -UseBasicParsing
}
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { Remove-Item $zip; throw 'The download has the wrong SHA-256 and was deleted' }
$unpacked = Join-Path $root 'sdk\unpack'
Expand-Archive $zip $unpacked -Force
$exe = Get-ChildItem $unpacked -Recurse -Filter rexglue.exe | Select-Object -First 1
Move-Item (Split-Path (Split-Path $exe.FullName)) $target
Remove-Item $unpacked -Recurse -Force -ErrorAction SilentlyContinue
"ReXGlue SDK $version is in $target"

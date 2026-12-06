<#
.SYNOPSIS
  Scans the release files in dist\ with Microsoft Defender and VirusTotal. Local only: nothing is published or tagged.

.DESCRIPTION
  Takes the ZIP, the .tar.gz and the .AppImage of the current mod version (set(GW2_MOD_VERSION) in CMakeLists.txt) from
  dist\, or the files you name. Each file is scanned by Defender, then uploaded to VirusTotal, and the script waits for
  the result and prints the counts, the engines that flagged the file and the link to the report.

  The VirusTotal API key comes from the environment variable VT_API_KEY. Without it, the script uses the key saved in
  .dev\vt-api-key.dat, and asks for it once if there is none: the file is encrypted with your Windows account
  (DPAPI), so it only opens for you on this PC, and .dev\ is never committed. -ForgetKey deletes the saved key.
  The free key allows only a few requests a minute, so the script waits between them; a file takes
  a few minutes. Uploaded files are public on VirusTotal; these are the files you publish anyway.

.EXAMPLE
  .\tools\scan-release.ps1                 # asks for the key the first time, then remembers it
  .\tools\scan-release.ps1 -ForgetKey
  .\tools\scan-release.ps1 -SkipDefender
  .\tools\scan-release.ps1 -Files dist\GeometryWarsRetroEvolved2-v1.3.0-windows-x64.zip
#>
param(
    [string[]]$Files,
    [switch]$SkipDefender,
    [switch]$SkipVirusTotal,
    [switch]$ForgetKey,
    [int]$TimeoutMinutes = 15
)
$ErrorActionPreference = 'Stop'
$Root = Split-Path $PSScriptRoot -Parent
$Api = 'https://www.virustotal.com/api/v3'
$PollSeconds = 20
$KeyFile = Join-Path $Root '.dev\vt-api-key.dat'

if ($ForgetKey) {
    Remove-Item -LiteralPath $KeyFile -Force -ErrorAction SilentlyContinue
    Write-Host 'The saved VirusTotal key is removed.'
    return
}

if (-not $Files) {
    $cmake = Get-Content (Join-Path $Root 'CMakeLists.txt') -Raw
    if ($cmake -notmatch '(?m)^\s*set\(\s*GW2_MOD_VERSION\s+"(\d+\.\d+\.\d+)"\s*\)') { throw 'set(GW2_MOD_VERSION "x.y.z") not found in CMakeLists.txt' }
    $version = $Matches[1]
    $Files = Get-ChildItem (Join-Path $Root 'dist') -File |
        Where-Object { $_.Name -like "*-v$version-*" -and $_.Extension -in '.zip', '.gz', '.AppImage' } |
        ForEach-Object { $_.FullName }
}
$Files = @($Files | ForEach-Object { (Resolve-Path $_).Path })
if ($Files.Count -eq 0) { throw 'No release files found in dist\. Run tools\package-release.ps1 (and tools\package-linux.sh) first.' }
Write-Host "Files to scan:"
$Files | ForEach-Object { Write-Host "  $_" }

if (-not $SkipDefender) {
    Write-Host ''
    Write-Host '=== Microsoft Defender ===' -ForegroundColor Cyan
    foreach ($file in $Files) {
        $started = Get-Date
        Start-MpScan -ScanType CustomScan -ScanPath $file
        $found = @(Get-MpThreatDetection | Where-Object { $_.InitialDetectionTime -ge $started })
        if ($found.Count -eq 0) { Write-Host "  clean: $(Split-Path $file -Leaf)" -ForegroundColor Green }
        else {
            Write-Host "  DETECTION: $(Split-Path $file -Leaf)" -ForegroundColor Red
            $found | ForEach-Object { Write-Host "    threat id $($_.ThreatID), resources: $($_.Resources -join ', ')" }
        }
    }
}

if ($SkipVirusTotal) { return }

function ConvertTo-PlainText([securestring]$secure) {
    $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
    try { return [Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) } finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
}

$key = $env:VT_API_KEY
if (-not $key -and (Test-Path -LiteralPath $KeyFile)) {
    try { $key = ConvertTo-PlainText ((Get-Content -LiteralPath $KeyFile -Raw).Trim() | ConvertTo-SecureString) }
    catch { Write-Warning "The saved key in $KeyFile cannot be read here; it will be asked for again." }
}
if (-not $key) {
    $secure = Read-Host 'VirusTotal API key' -AsSecureString
    $key = ConvertTo-PlainText $secure
    if ($key) {
        New-Item -ItemType Directory -Force -Path (Split-Path $KeyFile) | Out-Null
        $secure | ConvertFrom-SecureString | Set-Content -LiteralPath $KeyFile
        Write-Host "The key is saved, encrypted for your Windows account, in $KeyFile"
    }
}
if (-not $key) { throw 'No API key given.' }
$Headers = @{ 'x-apikey' = $key }

# Uploads with curl.exe (Windows 10 and later): multipart forms need it in Windows PowerShell 5.1. The key goes in on
# standard input, so it does not show in the process list.
function Send-ToVirusTotal([string]$path) {
    $config = 'header = "x-apikey: ' + $key + '"'
    $raw = $config | & curl.exe --silent --show-error --config - --form "file=@$path" "$Api/files"
    if ($LASTEXITCODE -ne 0) { throw "curl.exe failed ($LASTEXITCODE)" }
    $answer = $raw | ConvertFrom-Json
    if ($answer.error) { throw "VirusTotal: $($answer.error.code): $($answer.error.message)" }
    return $answer.data.id
}

Write-Host ''
Write-Host '=== VirusTotal ===' -ForegroundColor Cyan
$summary = @()
foreach ($file in $Files) {
    $name = Split-Path $file -Leaf
    $size = (Get-Item $file).Length
    if ($size -gt 32MB) { Write-Warning "$name is larger than 32 MB: the free upload path does not take it; upload it on the website."; continue }
    $hash = (Get-FileHash $file -Algorithm SHA256).Hash.ToLower()
    Write-Host "  uploading $name ..."
    $analysisId = Send-ToVirusTotal $file
    $deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    $analysis = $null
    do {
        Start-Sleep -Seconds $PollSeconds
        $analysis = Invoke-RestMethod -Uri "$Api/analyses/$analysisId" -Headers $Headers
        Write-Host "    status: $($analysis.data.attributes.status)"
    } while ($analysis.data.attributes.status -ne 'completed' -and (Get-Date) -lt $deadline)
    if ($analysis.data.attributes.status -ne 'completed') {
        Write-Warning "$name: no result after $TimeoutMinutes minutes. Open https://www.virustotal.com/gui/file/$hash later."
        continue
    }
    $stats = $analysis.data.attributes.stats
    $flagged = @($analysis.data.attributes.results.PSObject.Properties |
        Where-Object { $_.Value.category -in 'malicious', 'suspicious' } |
        ForEach-Object { "$($_.Value.engine_name): $($_.Value.result)" })
    $colour = if ($stats.malicious -gt 0) { 'Red' } elseif ($stats.suspicious -gt 0) { 'Yellow' } else { 'Green' }
    Write-Host ("  {0}: malicious {1}, suspicious {2}, undetected {3}, harmless {4}" -f $name, $stats.malicious, $stats.suspicious, $stats.undetected, $stats.harmless) -ForegroundColor $colour
    $flagged | ForEach-Object { Write-Host "    $_" }
    Write-Host "    https://www.virustotal.com/gui/file/$hash"
    $summary += [pscustomobject]@{ File = $name; Malicious = $stats.malicious; Suspicious = $stats.suspicious }
}
Write-Host ''
$summary | Format-Table -AutoSize
Write-Host 'A single hit from an unknown engine is common for unsigned builds. Several hits from well-known engines are not.'

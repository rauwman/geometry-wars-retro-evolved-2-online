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

$defenderClean = $null
if (-not $SkipDefender) {
    $defenderClean = $true
    Write-Host ''
    Write-Host '=== Microsoft Defender ===' -ForegroundColor Cyan
    foreach ($file in $Files) {
        $started = Get-Date
        Start-MpScan -ScanType CustomScan -ScanPath $file
        $found = @(Get-MpThreatDetection | Where-Object { $_.InitialDetectionTime -ge $started })
        if ($found.Count -eq 0) { Write-Host "  clean: $(Split-Path $file -Leaf)" -ForegroundColor Green }
        else {
            $defenderClean = $false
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

# Uploads with .NET's HttpClient: Windows PowerShell 5.1 has no multipart forms of its own, and piping the key into
# curl.exe adds a byte order mark in some consoles, which curl then rejects. Returns $false when VirusTotal already has
# the file in its queue, which is fine: the result is then fetched by the file's hash. Files over 32 MB go to a one-time
# upload address that VirusTotal hands out first (up to 650 MB, also with the free key).
function Send-ToVirusTotal([string]$path) {
    Add-Type -AssemblyName System.Net.Http
    $target = "$Api/files"
    if ((Get-Item $path).Length -gt 32MB) {
        $target = (Invoke-RestMethod -Uri "$Api/files/upload_url" -Headers $Headers).data
        if (-not $target) { throw 'VirusTotal gave no upload address.' }
    }
    $client = New-Object System.Net.Http.HttpClient
    $client.Timeout = [TimeSpan]::FromMinutes(30)
    $stream = [IO.File]::OpenRead($path)
    try {
        $client.DefaultRequestHeaders.Add('x-apikey', $key)
        $form = New-Object System.Net.Http.MultipartFormDataContent
        # VirusTotal's upload server answers "Malformed" to a quoted boundary and to the filename* that .NET adds, so
        # both headers are written here.
        $boundary = $form.Headers.ContentType.Parameters | Where-Object { $_.Name -eq 'boundary' }
        $boundary.Value = $boundary.Value.Trim('"')
        $file = New-Object System.Net.Http.StreamContent $stream
        $file.Headers.ContentType = New-Object System.Net.Http.Headers.MediaTypeHeaderValue 'application/octet-stream'
        $disposition = New-Object System.Net.Http.Headers.ContentDispositionHeaderValue 'form-data'
        $disposition.Name = '"file"'
        $disposition.FileName = '"' + (Split-Path $path -Leaf) + '"'
        $file.Headers.ContentDisposition = $disposition
        $form.Add($file)
        $response = $client.PostAsync($target, $form).GetAwaiter().GetResult()
        $raw = $response.Content.ReadAsStringAsync().GetAwaiter().GetResult()
    } finally {
        $stream.Dispose()
        $client.Dispose()
    }
    try { $answer = $raw | ConvertFrom-Json }
    catch { throw "VirusTotal upload failed: HTTP $([int]$response.StatusCode): $raw" }
    if ($answer.error) {
        if ($answer.error.code -eq 'AlreadySubmittedError') { return $false }
        throw "VirusTotal: $($answer.error.code): $($answer.error.message)"
    }
    if (-not $response.IsSuccessStatusCode) { throw "VirusTotal upload failed: HTTP $([int]$response.StatusCode)" }
    return $true
}

# The report VirusTotal holds for a file hash, or $null while there is none or it has no engine results yet.
function Get-FileReport([string]$hash) {
    try { $report = Invoke-RestMethod -Uri "$Api/files/$hash" -Headers $Headers }
    catch {
        if ($_.Exception.Response -and [int]$_.Exception.Response.StatusCode -eq 404) { return $null }
        throw
    }
    $stats = $report.data.attributes.last_analysis_stats
    if (-not $stats) { return $null }
    $total = 0
    foreach ($property in $stats.PSObject.Properties) { $total += [int]$property.Value }
    if ($total -eq 0) { return $null }
    return $report.data.attributes
}

Write-Host ''
Write-Host '=== VirusTotal ===' -ForegroundColor Cyan
$summary = @()
foreach ($file in $Files) {
    $name = Split-Path $file -Leaf
    $hash = (Get-FileHash $file -Algorithm SHA256).Hash.ToLower()
    $report = Get-FileReport $hash
    if ($report) {
        Write-Host "  $name is already known to VirusTotal, using its report."
    } else {
        Write-Host "  uploading $name ..."
        if (-not (Send-ToVirusTotal $file)) { Write-Host '    already in the queue, waiting for its result.' }
        $deadline = (Get-Date).AddMinutes($TimeoutMinutes)
        while (-not $report -and (Get-Date) -lt $deadline) {
            Start-Sleep -Seconds $PollSeconds
            $report = Get-FileReport $hash
            if (-not $report) { Write-Host '    waiting ...' }
        }
    }
    if (-not $report) {
        Write-Warning "${name}: no result after $TimeoutMinutes minutes. Open https://www.virustotal.com/gui/file/$hash later."
        continue
    }
    $stats = $report.last_analysis_stats
    $flagged = @($report.last_analysis_results.PSObject.Properties |
        Where-Object { $_.Value.category -in 'malicious', 'suspicious' } |
        ForEach-Object { "$($_.Value.engine_name): $($_.Value.result)" })
    $colour = if ($stats.malicious -gt 0) { 'Red' } elseif ($stats.suspicious -gt 0) { 'Yellow' } else { 'Green' }
    Write-Host ("  {0}: malicious {1}, suspicious {2}, undetected {3}, harmless {4}" -f $name, $stats.malicious, $stats.suspicious, $stats.undetected, $stats.harmless) -ForegroundColor $colour
    $flagged | ForEach-Object { Write-Host "    $_" }
    Write-Host "    https://www.virustotal.com/gui/file/$hash"
    $engines = [int]$stats.malicious + [int]$stats.suspicious + [int]$stats.undetected + [int]$stats.harmless
    $summary += [pscustomobject]@{ File = $name; Malicious = $stats.malicious; Suspicious = $stats.suspicious; Engines = $engines; Hash = $hash }
}
Write-Host ''
$summary | Select-Object File, Malicious, Suspicious | Format-Table -AutoSize
Write-Host 'A single hit from an unknown engine is common for unsigned builds. Several hits from well-known engines are not.'

# A block for the release notes. Paste it only when every file was scanned and the counts are what you want to say.
if ($summary.Count -gt 0) {
    Write-Host ''
    Write-Host '--- for the release notes ---' -ForegroundColor Cyan
    Write-Host '### Virus scan'
    Write-Host ''
    $when = Get-Date -Format 'yyyy-MM-dd'
    $defender = if ($defenderClean -eq $true) { 'Microsoft Defender found nothing, and ' } else { '' }
    Write-Host ("{0}VirusTotal scanned the files on {1}. Each report is linked, the numbers are the engines that flagged the file." -f $defender, $when)
    Write-Host ''
    foreach ($row in $summary) {
        Write-Host ("- [{0}](https://www.virustotal.com/gui/file/{1}): {2} of {3} engines" -f $row.File, $row.Hash, ([int]$row.Malicious + [int]$row.Suspicious), $row.Engines)
    }
    Write-Host ''
    Write-Host '--- end ---'
}

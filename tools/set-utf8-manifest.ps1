# Gives a program the manifest that makes UTF-8 the code page of its process. Replaces the manifest it has.
#   tools\set-utf8-manifest.ps1 -Program <file>
param([Parameter(Mandatory)][string]$Program)
$ErrorActionPreference = 'Stop'
$manifest = @'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <activeCodePage xmlns="http://schemas.microsoft.com/SMI/2019/WindowsSettings">UTF-8</activeCodePage>
    </windowsSettings>
  </application>
</assembly>
'@
Add-Type -Namespace Gw2 -Name Resources -MemberDefinition @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr BeginUpdateResourceW(string file, bool deleteExisting);
[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool UpdateResourceW(IntPtr update, IntPtr type, IntPtr name, ushort language, byte[] data, uint size);
[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool EndUpdateResourceW(IntPtr update, bool discard);
'@
function Stop-Update([string]$What) {
    throw "$What failed for ${Program}: $([ComponentModel.Win32Exception]::new([Runtime.InteropServices.Marshal]::GetLastWin32Error()).Message)"
}
$path = (Resolve-Path -LiteralPath $Program).ProviderPath
$data = [Text.Encoding]::UTF8.GetBytes($manifest.Replace("`r`n", "`n"))
$update = [Gw2.Resources]::BeginUpdateResourceW($path, $false)
if ($update -eq [IntPtr]::Zero) { Stop-Update 'BeginUpdateResource' }
# Type 24 is RT_MANIFEST, name 1 the manifest of a program, 1033 the language lld-link and link.exe write it with.
if (-not [Gw2.Resources]::UpdateResourceW($update, [IntPtr]24, [IntPtr]1, 1033, $data, $data.Length)) { Stop-Update 'UpdateResource' }
if (-not [Gw2.Resources]::EndUpdateResourceW($update, $false)) { Stop-Update 'EndUpdateResource' }

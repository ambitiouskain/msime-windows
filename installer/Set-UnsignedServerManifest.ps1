# Replace the Server's official uiAccess=true manifest with a launchable unsigned manifest.
#
# The official server/MetasequoiaImeServer.manifest requests uiAccess=true. Windows only
# grants that privilege to an Authenticode-signed binary in a trusted install directory;
# an unsigned copy is rejected at CreateProcess with Win32 error 740. This script is for
# local/unsigned packaging only. Signed distributions must keep the official manifest and
# sign the Server after embedding it.
[CmdletBinding()]
param(
    # Defaults are resolved below: Windows PowerShell does not populate $PSScriptRoot
    # while parameter default expressions are being evaluated.
    [string]$ServerBinary,
    [string]$ManifestPath,
    [string]$ManifestTool
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($ServerBinary)) {
    # Patch the build output before Prepare-PackageFiles.ps1 copies it into server_exe/.
    $ServerBinary = Join-Path (Split-Path -Parent $scriptRoot) 'server\build-release\bin\Release\MetasequoiaImeServer.exe'
}
if ([string]::IsNullOrWhiteSpace($ManifestPath)) {
    $ManifestPath = Join-Path $scriptRoot 'MetasequoiaImeServer.unsigned.manifest'
}

if (-not (Test-Path -LiteralPath $ServerBinary -PathType Leaf)) {
    throw "Server binary not found: $ServerBinary"
}
if (-not (Test-Path -LiteralPath $ManifestPath -PathType Leaf)) {
    throw "Unsigned manifest not found: $ManifestPath"
}
if ([string]::IsNullOrWhiteSpace($ManifestTool)) {
    $ManifestTool = (Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\mt.exe' |
        Sort-Object FullName -Descending | Select-Object -First 1).FullName
}
if ([string]::IsNullOrWhiteSpace($ManifestTool) -or -not (Test-Path -LiteralPath $ManifestTool -PathType Leaf)) {
    throw 'mt.exe not found in the Windows SDK.'
}

$binary = (Resolve-Path -LiteralPath $ServerBinary).Path
$manifest = (Resolve-Path -LiteralPath $ManifestPath).Path
& $ManifestTool -manifest $manifest "-outputresource:$binary;1"
if ($LASTEXITCODE -ne 0) {
    throw "Unsigned manifest embedding failed ($LASTEXITCODE)"
}

$probe = Join-Path ([IO.Path]::GetTempPath()) ("msime-unsigned-manifest-" + [Guid]::NewGuid() + '.xml')
try {
    & $ManifestTool "-inputresource:$binary;#1" "-out:$probe"
    if ($LASTEXITCODE -ne 0) {
        throw "Unsigned manifest verification failed ($LASTEXITCODE)"
    }
    $embedded = Get-Content -LiteralPath $probe -Raw
    if ($embedded -notmatch 'uiAccess\s*=\s*["'']false["'']') {
        throw 'Embedded Server manifest still requests uiAccess=true.'
    }
    Write-Host "Verified unsigned Server manifest: uiAccess=false ($binary)"
}
finally {
    Remove-Item -LiteralPath $probe -Force -ErrorAction SilentlyContinue
}

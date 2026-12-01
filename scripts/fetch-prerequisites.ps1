[CmdletBinding()]
param([string]$RepoRoot = (Split-Path -Parent $PSScriptRoot))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$directory = Join-Path $RepoRoot 'prerequisites'
$lock = Get-Content -LiteralPath (Join-Path $directory 'lock.json') -Raw | ConvertFrom-Json
if ($lock.schema_version -ne 1 -or $lock.file -ne 'vc_redist.x64.exe') {
    throw 'Unsupported Windows prerequisite lock'
}
$path = Join-Path $directory $lock.file
if (-not (Test-Path -LiteralPath $path) -or
    (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() -ne $lock.sha256) {
    $incoming = $path + '.incoming'
    curl.exe -L --fail --retry 3 -o $incoming $lock.source
    if ($LASTEXITCODE -ne 0) { throw 'Could not download the locked Visual C++ runtime' }
    if ((Get-FileHash -LiteralPath $incoming -Algorithm SHA256).Hash.ToLowerInvariant() -ne $lock.sha256) {
        throw 'Visual C++ runtime SHA256 differs from the reviewed lock; refusing a different release'
    }
    Move-Item -LiteralPath $incoming -Destination $path -Force
}
if ((Get-Item -LiteralPath $path).Length -ne $lock.size_bytes) { throw 'Visual C++ runtime size differs from lock' }
$signature = Get-AuthenticodeSignature -LiteralPath $path
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|,\s*)CN=Microsoft Corporation(,|$)') {
    throw 'Visual C++ runtime must have a valid Microsoft Corporation Authenticode signature'
}
Write-Host "Verified offline VC++ runtime $($lock.version): $($lock.sha256)"

param([ValidateSet('x64','x86')][string]$Architecture = 'x64')
$vsPath = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
$environmentLines = & $env:COMSPEC /d /c (Join-Path $PSScriptRoot 'capture-msvc.cmd') $Architecture
if ($LASTEXITCODE -ne 0) { throw 'vcvarsall failed' }
foreach ($line in $environmentLines) {
    if ($line -match '^([^=]+)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}
$env:PATH = 'C:\Users\Kain\AppData\Roaming\Python\Python314\Scripts;' + $env:PATH
# vcpkg lives in the ignored .work directory at the repository root.
$env:VCPKG_ROOT = (Resolve-Path (Join-Path $PSScriptRoot '..\..\.work\vcpkg')).Path
$env:VCPKG_INSTALLATION_ROOT = $env:VCPKG_ROOT
$env:VCPKG_VISUAL_STUDIO_PATH = $vsPath
$env:PYTHONUTF8 = '1'
$env:VCPKG_MAX_CONCURRENCY = '12'
$env:VSLANG = '1033'

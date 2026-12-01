# Compile only the prerequisite result handling into a non-installing probe.
# The Microsoft redistributable, registry writes, and production installer are never executed.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$source = [IO.File]::ReadAllText((Join-Path $PSScriptRoot '../msime_setup.iss'))
$function = [regex]::Match($source, '(?s)function VCRuntimeInstallProblem\(.*?\r?\nend;').Value
if (-not $function) { throw 'VCRuntimeInstallProblem is missing' }
$versionFunction = [regex]::Match($source, '(?s)function VCRuntimeVersionSatisfiesMinimum\(.*?\r?\nend;').Value
if (-not $versionFunction) { throw 'VCRuntimeVersionSatisfiesMinimum is missing' }
$command = Get-Command ISCC.exe -ErrorAction SilentlyContinue
$iscc = if ($command) { $command.Source } else { Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe' }
if (-not (Test-Path -LiteralPath $iscc)) { throw 'ISCC.exe is unavailable' }
$work = Join-Path ([IO.Path]::GetTempPath()) ('msime-vc-runtime-' + [Guid]::NewGuid())
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $probe = Join-Path $work 'probe.iss'
    $resultPath = Join-Path $work 'result.txt'
    @"
[Setup]
AppName=VC runtime result probe
AppVersion=1
CreateAppDir=no
PrivilegesRequired=lowest
Uninstallable=no
OutputDir=$work
OutputBaseFilename=vc-runtime-probe
[Code]
const VCRuntimeMinMinor = 44;
$versionFunction
$function

procedure Check(const Launched: Boolean; const Code: Integer; const Installed: Boolean;
  const ExpectedSuccess, ExpectedRestart: Boolean);
var
  Restart: Boolean;
  Problem: String;
begin
  Restart := False;
  Problem := VCRuntimeInstallProblem(Launched, Code, Installed, Restart);
  if ((Problem = '') <> ExpectedSuccess) or (Restart <> ExpectedRestart) then
    RaiseException('Unexpected prerequisite result for exit code ' + IntToStr(Code));
end;

function InitializeSetup: Boolean;
begin
  if VCRuntimeVersionSatisfiesMinimum(1, 14, 43) then RaiseException('14.43 must be rejected');
  if not VCRuntimeVersionSatisfiesMinimum(1, 14, 44) then RaiseException('14.44 must be accepted');
  if VCRuntimeVersionSatisfiesMinimum(0, 14, 44) then RaiseException('Uninstalled runtime must be rejected');
  if VCRuntimeVersionSatisfiesMinimum(1, 13, 99) then RaiseException('Old major version must be rejected');
  Check(False, 5, False, False, False);
  Check(True, 0, True, True, False);
  Check(True, 0, False, False, False);
  Check(True, 1638, True, True, False);
  Check(True, 1638, False, False, False);
  Check(True, 1603, True, False, False);
  Check(True, 3010, True, False, True);
  Check(True, 3010, False, False, True);
  Check(True, 1641, True, False, True);
  SaveStringToFile('$resultPath', 'ok', False);
  Result := False;
end;
"@ | Set-Content -LiteralPath $probe -Encoding utf8
    & $iscc /Q $probe
    if ($LASTEXITCODE -ne 0) { throw "VC runtime probe compilation failed ($LASTEXITCODE)" }
    $process = Start-Process (Join-Path $work 'vc-runtime-probe.exe') -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES' -WindowStyle Hidden -PassThru -Wait
    if (-not (Test-Path -LiteralPath $resultPath) -or [IO.File]::ReadAllText($resultPath) -ne 'ok') {
        throw "VC runtime probe failed ($($process.ExitCode))"
    }
    Write-Host 'VC runtime probe passed 13 version-boundary, launch, recheck, failure, and reboot outcomes'
} finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}

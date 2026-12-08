# Builds the Windows desktop app as dist\OpenHolter-<version>-windows.zip (a folder with OpenHolter.exe).
#
#   powershell -ExecutionPolicy Bypass -File packaging\build_windows.ps1          # build and zip
#   powershell -ExecutionPolicy Bypass -File packaging\build_windows.ps1 -Smoke   # also start it once
#
# Run from any folder, with a Python that has: pip install -e ".[desktop]" pyinstaller
# The GitHub workflow .github/workflows/windows.yml runs this with -Smoke. The exe is not signed:
# Windows SmartScreen warns about it until it is.
param([switch]$Smoke)
$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

$py = if ($env:PYTHON) { $env:PYTHON } else { "python" }
$version = & $py -c "import openholter; print(openholter.__version__)"
$build = if ($env:OPENHOLTER_BUILD) { $env:OPENHOLTER_BUILD } else { Join-Path (Get-Location) "build\windows" }
$env:OPENHOLTER_BUILD = $build

& $py packaging\make_icon.py "$build\icons"
if ($LASTEXITCODE) { throw "make_icon failed" }
& $py -m PyInstaller --noconfirm --log-level WARN --distpath "$build\dist" --workpath "$build\work" packaging\openholter.spec
if ($LASTEXITCODE) { throw "PyInstaller failed" }

$app = Join-Path $build "dist\OpenHolter"
$exe = Join-Path $app "OpenHolter.exe"
if (-not (Test-Path $exe)) { throw "no $exe" }

if ($Smoke) {
  # Start the app in the background (no window), wait for its web server, check the version, stop it.
  # A build machine has no Bluetooth: the app keeps looking for the strap, which is fine here.
  $p = Start-Process -FilePath $exe -ArgumentList "--background" -PassThru
  $ok = $false
  for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Seconds 1
    try { $s = Invoke-RestMethod -Uri "http://127.0.0.1:8765/api/status" -TimeoutSec 2 } catch { continue }
    Write-Host "smoke test: OpenHolter $($s.version) answers, state $($s.state)"
    $ok = $s.version -eq $version
    break
  }
  if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
  Get-Process OpenHolter -ErrorAction SilentlyContinue | Stop-Process -Force
  $log = Join-Path $env:APPDATA "OpenHolter\logs\openholter.log"
  if (Test-Path $log) { Write-Host "--- log ---"; Get-Content $log -Tail 40 }
  if (-not $ok) { throw "smoke test: the app did not answer on port 8765 with version $version within 60 s" }
}

New-Item -ItemType Directory -Force -Path dist | Out-Null
$zip = "dist\OpenHolter-$version-windows.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $app -DestinationPath $zip
Write-Host $zip

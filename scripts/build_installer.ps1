<#
.SYNOPSIS
  Packages VideoUpscale Studio v0.2.0 (Native WebView2 UI + C++ Engine + Watermark Removal & 3D Overlay)
  with ZERO Python/PyInstaller bloat and builds the Windows Inno Setup installer (.exe).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts/build_installer.ps1
#>
param(
  [switch]$RebuildCpp
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root 'build'
$cliExe = Join-Path $buildDir 'src\videoupscale.exe'
$uiExe = Join-Path $buildDir 'ui_native\VideoUpscaleUI.exe'

if ($RebuildCpp -or -not (Test-Path $cliExe) -or -not (Test-Path $uiExe)) {
  Write-Host "[installer] Building C++ engine + Native WebView2 UI..."
  & (Join-Path $PSScriptRoot 'build.ps1')
}

$stageDir = Join-Path $buildDir 'dist_stage'
if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null

Write-Host "[installer] Staging lightweight native application -> $stageDir"

# 1. Native WebView2 UI executable + loader + web UI assets
Copy-Item -Force $uiExe $stageDir
$wvDll = Join-Path $buildDir 'ui_native\WebView2Loader.dll'
if (-not (Test-Path $wvDll)) { $wvDll = Join-Path $root 'third_party\webview2\WebView2Loader.dll' }
Copy-Item -Force $wvDll $stageDir
Copy-Item -Recurse -Force (Join-Path $root 'ui_web') (Join-Path $stageDir 'ui_web')

# 2. C++ CLI engine + only the 5 linked FFmpeg DLLs + OpenCV runtime DLL
Copy-Item -Force $cliExe $stageDir
Copy-Item -Force (Join-Path $buildDir 'src\*.dll') $stageDir

# 3. Configs & docs
Copy-Item -Recurse -Force (Join-Path $root 'configs') (Join-Path $stageDir 'configs')
foreach ($doc in @('README.md', 'LICENSE-NOTES.md')) {
  $dp = Join-Path $root $doc
  if (Test-Path $dp) { Copy-Item -Force $dp $stageDir }
}

$stageSizeMb = [math]::Round(((Get-ChildItem -Recurse -File $stageDir | Measure-Object Length -Sum).Sum / 1MB), 2)
Write-Host "[installer] Staged total unpacked size: $stageSizeMb MB (was 538.26 MB in v0.1.1!)"

# 4. Locate Inno Setup 6 ISCC.exe
$isccCandidates = @(
  "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
  'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
  'C:\Program Files\Inno Setup 6\ISCC.exe'
)
$iscc = $isccCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 (ISCC.exe) not found." }

Write-Host "[installer] Compiling Inno Setup installer via $iscc..."
& $iscc (Join-Path $root 'installer\VideoUpscale.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }

$setupExe = Join-Path $buildDir 'installer\VideoUpscale-0.3.0-Setup.exe'
if (-not (Test-Path $setupExe)) { throw "Expected installer not found at $setupExe" }

$prodDir = Join-Path $root 'production'
New-Item -ItemType Directory -Force -Path $prodDir | Out-Null
Copy-Item -Force $setupExe (Join-Path $prodDir 'VideoUpscale-0.3.0-Setup.exe')

$sizeMb = [math]::Round((Get-Item $setupExe).Length / 1MB, 2)
Write-Host "[installer] DONE -> $setupExe ($sizeMb MB) & copied to $prodDir"

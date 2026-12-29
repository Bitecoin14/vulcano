# Builds and tests on Windows. Usage: scripts\build.ps1 [-Preset windows|windows-gui]
param([ValidateSet('windows', 'windows-gui')][string]$Preset = 'windows')
$ErrorActionPreference = 'Stop'
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = 'C:\src\vcpkg' }
$env:VCPKG_DISABLE_METRICS = '1'

# Use Microsoft's compiler, CMake and Ninja, whatever else is on the PATH.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio Build Tools with the C++ workload were not found.' }
$root = Split-Path $PSScriptRoot
$bat = Join-Path $env:TEMP "vulcano-build-$PID.cmd"
@"
@echo off
set "PATH=${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;%PATH%"
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem Microsoft's script replaces this with the vcpkg inside Visual Studio, which would build some libraries a second time.
set "VCPKG_ROOT=$env:VCPKG_ROOT"
set "PATH=$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
cd /d "$root"
cmake --preset $Preset || exit /b 1
cmake --build build\$Preset || exit /b 1
ctest --test-dir build\$Preset --output-on-failure -j $env:NUMBER_OF_PROCESSORS
"@ | Set-Content -Encoding ascii $bat
cmd /c $bat
$code = $LASTEXITCODE
Remove-Item $bat
exit $code

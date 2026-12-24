# Builds the website's menu (site\menu\vintage-menu.js, .wasm, .pak) from the cheat's own menu sources.
# Needs Emscripten (emsdk, installed and activated) and Python with numpy and Pillow. Downloads nothing.
#   powershell -File scripts\build-web-menu.ps1 [-Emsdk <folder>] [-DebugBuild]
param([string]$Emsdk = $(if ($env:EMSDK) { $env:EMSDK } else { "$env:USERPROFILE\emsdk" }), [switch]$DebugBuild)
$ErrorActionPreference = 'Stop'

$env:VINTAGE_EMXX = "$Emsdk\upstream\emscripten\em++.exe"
if (-not (Test-Path $env:VINTAGE_EMXX)) { throw "No Emscripten in $Emsdk" }
$python = (Get-Command python).Source # before emsdk puts its own first, which has no numpy
$env:EMSDK_QUIET = '1'
cmd /c "`"$Emsdk\emsdk_env.bat`" >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^(EM[^=]*|PATH)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
(Get-Process -Id $PID).PriorityClass = 'BelowNormal'
& $python "$PSScriptRoot\..\web\tools\build.py" $(if ($DebugBuild) { '--debug' })
exit $LASTEXITCODE

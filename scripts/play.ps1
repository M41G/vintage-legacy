# Starts the 2018 client borderless at 2560x1600 with -insecure, then injects Vintage once the game
# window has been up for 5 seconds. Steam must already be running.
#   powershell -ExecutionPolicy Bypass -File scripts\play.ps1
# After unloading from the menu (footer button), inject a rebuilt DLL into the running game:
#   powershell -ExecutionPolicy Bypass -File scripts\play.ps1 -InjectOnly
param(
    [string]$Game     = "$env:USERPROFILE\Documents\My Games\Legacy\csgo.exe",
    [string]$Injector = "$PSScriptRoot\..\..\..\build_x86\Release\inject.exe",
    [string]$Dll      = "$PSScriptRoot\..\CSGO SDK\stable\Vintage.dll",
    [int]$Width = 2560,
    [int]$Height = 1600,
    [int]$DelaySeconds = 5,
    [switch]$InjectOnly
)
$ErrorActionPreference = 'Stop'

foreach ($path in $Game, $Injector, $Dll) {
    if (-not (Test-Path $path)) { throw "Not found: $path" }
}
if ($InjectOnly) {
    $game = Get-Process csgo -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $game) { throw 'CS:GO is not running; start it without -InjectOnly.' }
}
else {
if (Get-Process csgo -ErrorAction SilentlyContinue) { throw 'CS:GO is already running. Close it first, or use -InjectOnly.' }

# exclusive fullscreen crashes this client, so borderless at the screen's resolution
# -condebug: the console is also written to csgo/console.log, which keeps the last messages before an engine exit
$arguments = '-steam', '-insecure', '-windowed', '-noborder', '-novid', '-console', '-condebug', '-w', $Width, '-h', $Height
$game = Start-Process $Game -WorkingDirectory (Split-Path $Game) -ArgumentList $arguments -PassThru
Write-Host "Started CS:GO (pid $($game.Id)) at ${Width}x$Height."

# Vintage does not wait for the game's DLLs, so count from the window, not from process start
while ($game.MainWindowHandle -eq 0) {
    if ($game.HasExited) { throw 'CS:GO closed before its window opened.' }
    Start-Sleep -Milliseconds 250
    $game.Refresh()
}
Write-Host "Window is up; injecting in $DelaySeconds s."
Start-Sleep -Seconds $DelaySeconds
}

# keep the map that matches the DLL being injected, to read log.crash offsets after later rebuilds
$map = [IO.Path]::ChangeExtension($Dll, '.map')
if (Test-Path $map) { Copy-Item $map "$map.live" -Force }

& $Injector $Dll $game.Id
if ($LASTEXITCODE -ne 0) { throw "Injection failed (exit $LASTEXITCODE)." }

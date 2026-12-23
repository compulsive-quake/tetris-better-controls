# Builds the mod folder build\controls with the Zig from setup.ps1.
#   powershell -ExecutionPolicy Bypass -File build.ps1            # build
#   powershell -ExecutionPolicy Bypass -File build.ps1 -Install   # and copy it into the game's mods folder
# Set PPT2_DIR if the game is not in the default Steam library.
param([switch]$Install)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$zig = Get-ChildItem -Path tools -Filter zig.exe -Recurse -Depth 1 -ErrorAction SilentlyContinue |
    Select-Object -First 1
if (-not $zig) { throw 'Zig not found in tools\. Run setup.ps1 first.' }

New-Item -ItemType Directory -Force build/controls | Out-Null
& $zig.FullName c++ -target x86_64-windows-gnu -O2 -shared -s -Wall -Wextra -Wno-cast-function-type -Wno-missing-field-initializers `
    -fno-exceptions -fno-rtti -o build/controls/controls.dll src/canvas.cpp src/controls.cpp src/menu.cpp src/overlay.cpp src/profiles.cpp `
    -ld3d11 -ldxgi -luuid -ld2d1 -ldwrite -luser32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
Remove-Item build\controls\*.lib, build\controls\*.pdb -ErrorAction SilentlyContinue
Copy-Item mod/mod.ini, mod/icon.png build/controls
Write-Host 'built build\controls'

if ($Install) {
    $game = if ($env:PPT2_DIR) { $env:PPT2_DIR } else { 'C:\Program Files (x86)\Steam\steamapps\common\PuyoPuyoTetris2' }
    if (-not (Test-Path "$game\PuyoPuyoTetris2.exe")) { throw "game not found in $game (set PPT2_DIR)" }
    New-Item -ItemType Directory -Force "$game\mods\controls" | Out-Null
    Copy-Item build/controls/* "$game\mods\controls"
    Write-Host "installed to $game\mods\controls"
}

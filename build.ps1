# Builds build\dinput8.dll with the Zig from setup.ps1.
#   powershell -ExecutionPolicy Bypass -File build.ps1
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$zig = Get-ChildItem -Path tools -Filter zig.exe -Recurse -Depth 1 -ErrorAction SilentlyContinue |
    Select-Object -First 1
if (-not $zig) { throw 'Zig not found in tools\. Run setup.ps1 first.' }

New-Item -ItemType Directory -Force build | Out-Null
& $zig.FullName c++ -target x86_64-windows-gnu -O2 -shared -s -Wall -Wextra -Wno-cast-function-type -Wno-missing-field-initializers `
    -fno-exceptions -fno-rtti -o build/dinput8.dll src/menu.cpp src/overlay.cpp src/profiles.cpp src/tetris_better.cpp `
    src/canvas.cpp src/dinput8.def -ld3d11 -ldxgi -luuid -ld2d1 -ldwrite -luser32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw "mod build failed ($LASTEXITCODE)" }

Remove-Item build\*.lib, build\*.pdb -ErrorAction SilentlyContinue
Write-Host 'built build\dinput8.dll'

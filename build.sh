#!/usr/bin/env sh
# Builds build/dinput8.dll with the Zig from setup.ps1.
set -e
cd "$(dirname "$0")"
ZIG=$(ls -d tools/zig-*/ 2>/dev/null | head -1)zig.exe
mkdir -p build
"$ZIG" c++ -target x86_64-windows-gnu -O2 -shared -s -Wall -Wextra -Wno-cast-function-type -Wno-missing-field-initializers \
    -fno-exceptions -fno-rtti -o build/dinput8.dll src/menu.cpp src/overlay.cpp src/profiles.cpp src/tetris_better.cpp \
    src/canvas.cpp src/dinput8.def -ld3d11 -ldxgi -luuid -ld2d1 -ldwrite -luser32 -lgdi32
rm -f build/*.lib build/*.pdb
echo "built build/dinput8.dll"

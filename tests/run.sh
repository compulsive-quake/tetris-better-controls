#!/usr/bin/env sh
# Builds and runs the tests: the menu without the game, and loading the built mod (run build.ps1 first). The pictures of the screens go to build/test (as PNG if Python has Pillow).
# Needs the installed game for its menu font.
set -e
cd "$(dirname "$0")/.."
GAME="${PPT2_DIR:-/c/Program Files (x86)/Steam/steamapps/common/PuyoPuyoTetris2}"
ZIG=$(ls -d tools/zig-*/ 2>/dev/null | head -1)zig.exe
mkdir -p build/test
"$ZIG" c++ -target x86_64-windows-gnu -O2 -municode -Wall -Wextra -Wno-cast-function-type -Wno-missing-field-initializers \
    -fno-exceptions -fno-rtti -DMENU_TEST -o build/test/menu_test.exe tests/menu_test.cpp src/menu.cpp src/profiles.cpp \
    src/canvas.cpp -luuid -ld2d1 -ldwrite -luser32 -lgdi32 & A=$!
"$ZIG" c++ -target x86_64-windows-gnu -O2 -municode -Wall -Wextra -Wno-cast-function-type -fno-exceptions -fno-rtti \
    -o build/test/module_test.exe tests/module_test.cpp & B=$!
wait $A; wait $B
cd build/test
R=0
./module_test.exe ../controls/controls.dll || R=$?
./module_test.exe ../controls/controls.dll refused || R=$?
./menu_test.exe "$(cygpath -w "$GAME")\\" || R=$?
python - <<'P' || true
from pathlib import Path
from PIL import Image
for f in Path(".").glob("*.raw"):
    im = Image.frombytes("RGBa", (1920, 1080), f.read_bytes(), "raw", "BGRa").convert("RGBA")
    bg = Image.new("RGBA", im.size, (40, 70, 130, 255)); bg.alpha_composite(im); bg.convert("RGB").save(f.stem + ".png"); f.unlink()
P
exit $R

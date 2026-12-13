#!/usr/bin/env bash
# Renders the device UI on the PC into PNGs (needs g++, python3 + Pillow and a
# checkout of Arduino_GFX 1.4.x: GFX_DIR=/path/to/Arduino_GFX ./build.sh).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
gfx="${GFX_DIR:?set GFX_DIR to the Arduino_GFX library folder}/src"
out="${OUT_DIR:-$here/out}"
mkdir -p "$out"
g++ -std=gnu++17 -O1 -w -I"$here/stub" -I"$gfx" \
  "$here/preview.cpp" "$here/../../src/ui.cpp" "$here/../../src/aa.cpp" "$here/../../src/lookup.cpp" \
  "$gfx/Arduino_GFX.cpp" "$gfx/Arduino_G.cpp" "$gfx/canvas/Arduino_Canvas.cpp" \
  -o "$out/preview"
"$out/preview" "$out"
python3 - "$out" <<'PY'
import glob, os, sys
from PIL import Image
for p in glob.glob(os.path.join(sys.argv[1], "*.ppm")):
    img = Image.open(p)
    img.save(p[:-4] + ".png")
    img.resize((img.width * 3, img.height * 3), Image.NEAREST).save(p[:-4] + "@3x.png")
    os.remove(p)
PY
echo "PNGs in $out"

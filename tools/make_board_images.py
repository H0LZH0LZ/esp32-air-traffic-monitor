#!/usr/bin/env python3
"""Setzt die Bilder und GIFs der READMEs in das gezeichnete T-Display-S3.

    pip install pillow
    python3 tools/make_board_images.py            alle Bilder in docs/readme/ neu erzeugen
    python3 tools/make_board_images.py name.png   ein weiteres Bild aus docs/img/ aufnehmen

Quelle ist jeweils das gleichnamige Bild in docs/img/ (nur der Bildschirminhalt). Nach dessen Änderung neu laufen lassen.
"""
import sys
from pathlib import Path

from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parent.parent
SRC, OUT = ROOT / "docs/img", ROOT / "docs/readme"
BOARD = Image.open(ROOT / "tools/board.png").convert("RGBA")   # 792 x 334, Rand durchsichtig
X, Y, W, H = 86, 25, 526, 279                                   # sichtbare Fläche des Displays
FRAME = {}                                            # gezeichneter Rahmen um manche GIFs, in Pixeln


def screen(img, name):
    img = img.convert("RGB")
    edge = FRAME.get(name, 0)
    if edge:
        img = img.crop((edge, edge, img.width - edge, img.height - edge))
    out = BOARD.copy()
    out.paste(img.resize((W, H), Image.LANCZOS), (X, Y))
    return out


def build(name):
    src = Image.open(SRC / name)
    frames = [screen(f, name) for f in ImageSequence.Iterator(src)]
    if len(frames) == 1:
        frames[0].save(OUT / name, optimize=True)
    else:
        times = [f.info.get("duration", 100) for f in ImageSequence.Iterator(src)]
        # Eine Palette für alle Bilder, Farbe 255 ist der durchsichtige Rand
        sample = Image.new("RGB", (frames[0].width, frames[0].height * 6))
        for k in range(6):
            sample.paste(frames[k * len(frames) // 6].convert("RGB"), (0, k * frames[0].height))
        palette = sample.quantize(128, method=Image.Quantize.MEDIANCUT)
        hole = BOARD.getchannel("A").point(lambda a: 255 if a < 128 else 0)
        out = []
        for f in frames:
            p = f.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE)
            p.paste(255, mask=hole)
            out.append(p)
        out[0].save(OUT / name, save_all=True, append_images=out[1:], duration=times, loop=0, transparency=255, disposal=1, optimize=False)
    print(f"docs/readme/{name}: {len(frames)} Bild(er), {(OUT / name).stat().st_size / 1e6:.2f} MB")


OUT.mkdir(parents=True, exist_ok=True)
for item in sys.argv[1:] or sorted(p.name for p in OUT.iterdir()):
    build(item)

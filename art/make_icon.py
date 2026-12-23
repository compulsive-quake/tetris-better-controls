"""Draws docs/icon.png: a T tetromino with a gamepad in front of it.

    re/.venv/Scripts/python art/make_icon.py   (needs Pillow)
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

N = 1024  # drawing size; scaled down at the end
OUT = Path(__file__).resolve().parent.parent / "docs" / "icon.png"


def block(d, x, y, s, base, light, dark):
    b = s // 7
    d.rectangle([x, y, x + s - 1, y + s - 1], fill=dark)
    d.polygon([(x, y), (x + s, y), (x + s - b, y + b), (x + b, y + s - b), (x, y + s)], fill=light)
    d.rectangle([x + b, y + b, x + s - b - 1, y + s - b - 1], fill=base)
    d.rectangle([x, y, x + s - 1, y + s - 1], outline=(40, 16, 70), width=10)


def tetromino():
    im = Image.new("RGBA", (N, N))
    d = ImageDraw.Draw(im)
    s, x0, y0 = 250, 137, 70
    colors = ((168, 85, 247), (216, 180, 254), (107, 33, 168))
    for cx, cy in ((0, 0), (1, 0), (2, 0), (1, 1)):
        block(d, x0 + cx * s, y0 + cy * s, s, *colors)
    return im


def controller_mask():
    m = Image.new("L", (N, N))
    d = ImageDraw.Draw(m)
    d.rounded_rectangle([96, 470, 928, 760], radius=145, fill=255)
    d.ellipse([96, 520, 430, 960], fill=255)
    d.ellipse([594, 520, 928, 960], fill=255)
    return m


def controller():
    mask = controller_mask()
    im = Image.new("RGBA", (N, N))
    # outline + body
    outline = mask.filter(ImageFilter.MaxFilter(25))
    im.paste((15, 17, 24, 255), (0, 0), outline)
    im.paste((52, 58, 74, 255), (0, 0), mask)
    # top sheen
    sheen = Image.new("L", (N, N))
    ImageDraw.Draw(sheen).rounded_rectangle([160, 495, 864, 590], radius=48, fill=70)
    sheen = Image.composite(sheen, Image.new("L", (N, N)), mask)
    im.paste((255, 255, 255, 255), (0, 0), sheen)
    d = ImageDraw.Draw(im)
    # d-pad
    cx, cy, a, w = 285, 640, 105, 40
    d.rounded_rectangle([cx - a, cy - w, cx + a, cy + w], radius=14, fill=(226, 232, 240))
    d.rounded_rectangle([cx - w, cy - a, cx + w, cy + a], radius=14, fill=(226, 232, 240))
    # face buttons
    cx, cy, o, r = 739, 640, 82, 42
    for (dx, dy), col in (((0, -o), (250, 204, 21)), ((-o, 0), (59, 130, 246)),
                          ((o, 0), (239, 68, 68)), ((0, o), (34, 197, 94))):
        d.ellipse([cx + dx - r, cy + dy - r, cx + dx + r, cy + dy + r], fill=col, outline=(15, 17, 24), width=8)
    return im, outline


def main():
    t = tetromino()
    pad, outline = controller()
    shadow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    shadow.paste((0, 0, 0, 150), (0, 24), outline.filter(ImageFilter.GaussianBlur(18)))
    art = Image.alpha_composite(Image.alpha_composite(t, shadow), pad)
    art.resize((256, 256), Image.LANCZOS).save(OUT)
    print("wrote", OUT)


if __name__ == "__main__":
    main()

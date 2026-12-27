#!/usr/bin/env python3
"""Makes the GT4 SpecII Revisited application icon from packaging/icon-source.png (the R-Spec logo on black).

The logo in the middle of a black rounded square, the shape of the shared engine's own icon. Writes packaging/icon.png
(1024x1024: the window, Linux, macOS, iOS), packaging/icon.ico (Windows) and the Android launcher icons
(android/app/src/main/res/mipmap-*/ic_launcher.png). Needs Pillow:

    python3 packaging/make_icon.py
"""
import os

from PIL import Image, ImageChops, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
S = 1024                 # the icon's size
INSET, RADIUS = 32, 200  # the rounded square, as the engine's icon draws it
LOGO = 800               # the logo's width in it


def logo():
    """The picture without the black around it."""
    img = Image.open(os.path.join(HERE, "icon-source.png")).convert("RGBA")
    img = Image.alpha_composite(Image.new("RGBA", img.size, (0, 0, 0, 255)), img).convert("RGB")
    r, g, b = img.split()
    lit = ImageChops.lighter(ImageChops.lighter(r, g), b).point(lambda v: 255 if v > 30 else 0)
    return img.crop(lit.getbbox())


def draw():
    art = logo()
    art = art.resize((LOGO, round(art.height * LOGO / art.width)), Image.LANCZOS)
    face = Image.new("RGB", (S, S), (0, 0, 0))
    face.paste(art, ((S - art.width) // 2, (S - art.height) // 2))
    mask = Image.new("L", (S * 4, S * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle((INSET * 4, INSET * 4, (S - INSET) * 4 - 1, (S - INSET) * 4 - 1), radius=RADIUS * 4, fill=255)
    icon = face.convert("RGBA")
    icon.putalpha(mask.resize((S, S), Image.LANCZOS))
    return icon


def main():
    icon = draw()
    icon.save(os.path.join(HERE, "icon.png"), optimize=True)
    icon.save(os.path.join(HERE, "icon.ico"), sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    res = os.path.join(os.path.dirname(HERE), "android", "app", "src", "main", "res")
    for name, px in {"mdpi": 48, "hdpi": 72, "xhdpi": 96, "xxhdpi": 144, "xxxhdpi": 192}.items():
        out = os.path.join(res, "mipmap-" + name)
        os.makedirs(out, exist_ok=True)
        icon.resize((px, px), Image.LANCZOS).save(os.path.join(out, "ic_launcher.png"))
    print("icons written")


if __name__ == "__main__":
    main()

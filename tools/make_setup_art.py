#!/usr/bin/env python3
"""Pictures for Cover Flow PSP Setup (the PC app): its window banner and its icon.
Writes tools/setup_art/header.png and tools/setup_art/setup.ico."""
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

import gen_assets as ga

HERE = Path(__file__).resolve().parent
OUT = HERE / "setup_art"


def header(w=720, h=150):
    pic1 = Image.open(ga.ROOT / "assets" / "PIC1.PNG").convert("RGB")
    s = w / pic1.size[0]
    big = pic1.resize((w, int(pic1.size[1] * s)), Image.LANCZOS)
    y = int(big.size[1] * 0.42 - h / 2)
    img = big.crop((0, y, w, y + h)).convert("RGBA")
    # darker towards the left, where the name sits
    ramp = np.linspace(150, 20, w)[None, :] * np.ones((h, 1))
    img.alpha_composite(Image.merge("RGBA", [Image.new("L", (w, h), 4), Image.new("L", (w, h), 8),
                                             Image.new("L", (w, h), 22), Image.fromarray(ramp.astype(np.uint8))]))
    em = ga.emblem(118, color=(230, 240, 255))
    img.alpha_composite(em, (28, 6))
    wm = ga.wordmark("Cover Flow PSP", "InterDisplay-Bold.otf", 34, top=(255, 255, 255), bottom=(205, 220, 250),
                     edge=(0, 10, 40))
    img.alpha_composite(wm, (158, 38))
    d = ImageDraw.Draw(img)
    d.text((161, 88), "Setup  ·  installs the app and gets your box art", font=ga.F("Inter-Medium.otf", 15),
           fill=(200, 215, 245, 255))
    return img.convert("RGB")


def icon():
    S = 256
    base = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle((8, 8, S - 8, S - 8), radius=52, fill=255)
    grad = np.linspace(0, 1, S)[:, None]
    top, bot = np.array([60, 140, 255]), np.array([12, 34, 110])
    rgb = (top * (1 - grad[..., None]) + bot * grad[..., None]) * np.ones((1, S, 1))
    tile = Image.fromarray(rgb.astype(np.uint8), "RGB").convert("RGBA")
    base.paste(tile, (0, 0), mask)
    glow = Image.new("L", (S, S), 0)
    ImageDraw.Draw(glow).ellipse((40, 10, 216, 170), fill=110)
    glow = glow.filter(ImageFilter.GaussianBlur(30))
    glow = Image.fromarray(np.minimum(np.asarray(glow), np.asarray(mask)))
    base.paste((140, 190, 255, 255), (0, 0), glow)
    em = ga.emblem(220, color=(240, 246, 255))
    base.alpha_composite(em, (18, 20))
    return base


def main():
    OUT.mkdir(exist_ok=True)
    header().save(OUT / "header.png")
    ic = icon()
    ic.save(OUT / "icon.png")
    ic.save(OUT / "setup.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print("written to", OUT)


if __name__ == "__main__":
    main()

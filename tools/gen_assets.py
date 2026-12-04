#!/usr/bin/env python3
"""
Cover Flow PSP - UI asset generator (runs on your PC, output goes in data/ui/).

  font.bin     Inter (SIL OFL 1.1) glyphs, 4 sizes, cp1252, one 8-bit alpha atlas
  bg.bin       the Stage background as 8-bit brightness; the PSP tints it with a
               256-colour ramp built from the UI colour (dark -> colour -> white-hot)
  sprites.bin  RGBA atlas: glows, pills, button icons, glass shapes, case parts
  ../src/sprites.h  sprite rectangles for the C code
  ../assets/ICON0.PNG, PIC1.PNG   the XMB icon and background
  ../data/covers/default/*.cvr    plain cases for games added after the cover pack
"""
import math, struct, sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
FONTS = HERE / "fonts"
OUT = ROOT / "data" / "ui"
sys.path.insert(0, str(HERE))
import build_covers as bc  # noqa: E402  (gen_cover, write_cvr)

rng = np.random.default_rng(7)


def F(name, size):
    return ImageFont.truetype(str(FONTS / name), size)


# --------------------------------------------------------------------------
# fonts
# --------------------------------------------------------------------------

FONT_SPECS = [  # id, file, px
    ("small", "Inter-Medium.otf", 11),
    ("body", "Inter-SemiBold.otf", 13),
    ("title", "InterDisplay-SemiBold.otf", 19),
    ("big", "InterDisplay-Bold.otf", 52),
]


def chars_for(fid):
    if fid == "big":
        return [ord(c) for c in "#ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"]
    out = list(range(32, 127)) + list(range(0xA0, 0x100))
    out += [b for b in range(0x80, 0xA0) if bytes([b]).decode("cp1252", "replace") != "�"]
    return out


def gen_fonts():
    AW, AH = 512, 512
    atlas = Image.new("L", (AW, AH), 0)
    glyphs = []                          # (font_idx, code, img, ox, oy, adv)
    metrics = []
    for fi, (fid, file, px) in enumerate(FONT_SPECS):
        f = F(file, px)
        asc, desc = f.getmetrics()
        metrics.append((px, asc + desc, asc))
        for code in chars_for(fid):
            ch = bytes([code]).decode("cp1252", "replace")
            adv = f.getlength(ch)
            bb = f.getbbox(ch, anchor="ls")
            if bb[2] <= bb[0] or bb[3] <= bb[1]:
                glyphs.append((fi, code, None, 0, 0, adv))
                continue
            im = Image.new("L", (bb[2] - bb[0] + 2, bb[3] - bb[1] + 2), 0)
            ImageDraw.Draw(im).text((1 - bb[0], 1 - bb[1]), ch, font=f, fill=255, anchor="ls")
            glyphs.append((fi, code, im, bb[0] - 1, bb[1] - 1, adv))
    # shelf pack, tallest first
    order = sorted([g for g in glyphs if g[2] is not None], key=lambda g: -g[2].size[1])
    pos = {}
    x = y = shelf = 0
    for g in order:
        w, h = g[2].size
        if x + w > AW:
            x, y, shelf = 0, y + shelf + 1, 0
        if y + h > AH:
            raise SystemExit("font atlas full")
        atlas.paste(g[2], (x, y))
        pos[(g[0], g[1])] = (x, y, w, h)
        x += w + 1
        shelf = max(shelf, h)
    print(f"font atlas used {y + shelf}/{AH} rows")
    out = bytearray(b"CFNT" + struct.pack("<HHB3x", AW, AH, len(FONT_SPECS)))
    for fi, (px, lh, asc) in enumerate(metrics):
        out += struct.pack("<BBBx", px, lh, asc)
        table = {g[1]: g for g in glyphs if g[0] == fi}
        for code in range(256):
            g = table.get(code)
            if not g:
                out += struct.pack("<HHBBbbH", 0, 0, 0, 0, 0, 0, 0)
                continue
            x0, y0, w, h = pos.get((fi, code), (0, 0, 0, 0))
            out += struct.pack("<HHBBbbH", x0, y0, w, h, g[3], g[4], int(round(g[5] * 16)))
    out += atlas.tobytes()
    (OUT / "font.bin").write_bytes(out)
    atlas.save(HERE / "cache" / "font_atlas.png")


# --------------------------------------------------------------------------
# stage background (brightness only)
# --------------------------------------------------------------------------

W, H, HORIZON = 480, 272, 150


def blur(a, r):
    im = Image.fromarray(np.clip(a * 255 / max(a.max(), 1e-6), 0, 255).astype(np.uint8), "L")
    b = np.asarray(im.filter(ImageFilter.GaussianBlur(r)), dtype=np.float32) / 255 * max(a.max(), 1e-6)
    return b


def bezier(p0, p1, p2, p3, n=400):
    t = np.linspace(0, 1, n)[:, None]
    return ((1 - t) ** 3) * p0 + 3 * ((1 - t) ** 2) * t * p1 + 3 * (1 - t) * t * t * p2 + t ** 3 * p3


def ribbons(side):
    """a bundle of thin light strands sweeping from a top corner down to the horizon"""
    S = 2
    im = Image.new("F", (W * S, H * S), 0.0)
    d = ImageDraw.Draw(im)
    for k in range(26):
        f = k / 25
        sx = (-40 + 70 * f) if side < 0 else (W + 40 - 70 * f)
        p0 = np.array([sx, -10 + 40 * f])
        p1 = np.array([W * (0.12 + 0.18 * f) if side < 0 else W * (0.88 - 0.18 * f), 30 + 60 * f])
        p2 = np.array([W * (0.30 + 0.05 * f) if side < 0 else W * (0.70 - 0.05 * f), HORIZON - 30 + 10 * f])
        p3 = np.array([W * (0.47 - 0.02 * f) if side < 0 else W * (0.53 + 0.02 * f), HORIZON - 2])
        pts = bezier(p0, p1, p2, p3) * S
        bright = (0.25 + 0.75 * (1 - abs(f - 0.35) * 1.6)) * (0.6 + 0.4 * rng.random())
        d.line([tuple(p) for p in pts], fill=float(max(0.08, bright)), width=1)
    a = np.asarray(im.resize((W, H), Image.LANCZOS), dtype=np.float32)
    return a


def gen_bg():
    y = np.arange(H, dtype=np.float32)[:, None]
    x = np.arange(W, dtype=np.float32)[None, :]
    base = np.zeros((H, W), np.float32)
    # sky: darkest at top, a little lift towards the horizon
    sky = 0.03 + 0.10 * np.clip(1 - (HORIZON - y) / HORIZON, 0, 1) ** 2.2
    base += np.where(y < HORIZON, sky, 0)
    # floor: dark, slightly lit near the horizon
    floor = 0.02 + 0.10 * np.exp(-(y - HORIZON) / 30)
    base += np.where(y >= HORIZON, floor, 0)
    # wide soft glow centred on the horizon
    glow = np.exp(-((y - HORIZON) / 18) ** 2) * np.exp(-((x - W / 2) / 210) ** 2)
    base += 0.35 * glow
    # the horizon line itself
    line = np.exp(-((y - HORIZON) / 1.1) ** 2) * (0.35 + 0.65 * np.exp(-((x - W / 2) / 260) ** 2))
    base += 0.9 * line
    # light ribbons from both top corners, with halos
    rib = ribbons(-1) + ribbons(+1)
    base += 0.55 * rib + 0.35 * blur(rib, 4) + 0.25 * blur(rib, 12)
    # their reflection on the floor, smeared vertically
    refl = np.zeros_like(base)
    m = rib[:HORIZON][::-1]
    n = min(H - HORIZON, m.shape[0])
    refl[HORIZON:HORIZON + n] = m[:n]
    refl = np.asarray(Image.fromarray(np.clip(refl * 255, 0, 255).astype(np.uint8), "L")
                      .filter(ImageFilter.BoxBlur(2)).resize((W, H)), dtype=np.float32) / 255
    streak = np.asarray(Image.fromarray(np.clip(refl * 255, 0, 255).astype(np.uint8))
                        .resize((W // 3, H)).resize((W, H), Image.BILINEAR), dtype=np.float32) / 255
    fade = np.clip(1 - (y - HORIZON) / (H - HORIZON), 0, 1) ** 1.5
    base += np.where(y >= HORIZON, (0.18 * refl + 0.25 * streak) * fade, 0)
    # floor light streaks under the horizon lights
    for cx in np.linspace(30, W - 30, 15):
        wv = 3 + 5 * rng.random()
        s = np.exp(-((x - cx) / wv) ** 2) * np.exp(-(y - HORIZON) / (40 + 60 * rng.random()))
        base += np.where(y >= HORIZON, 0.10 * s, 0)
    # wet-floor grain
    grain = blur(rng.random((H, W)).astype(np.float32), 0.8)
    base += np.where(y >= HORIZON, (grain - 0.5) * 0.035, 0)
    # bokeh in the sky
    bok = np.zeros_like(base)
    for _ in range(26):
        cx, cy, r = rng.uniform(0, W), rng.uniform(10, HORIZON - 15), rng.uniform(1.5, 6)
        bok += (0.2 + 0.5 * rng.random()) * np.exp(-(((x - cx) ** 2 + (y - cy) ** 2) / (r * r)))
    base += 0.35 * bok
    return save_bg("stage", base)


def save_bg(name, base, vignette=0.45):
    """tone-map a brightness image and write data/ui/bg_<name>.bin"""
    y = np.arange(H, dtype=np.float32)[:, None]
    x = np.arange(W, dtype=np.float32)[None, :]
    vig = 1 - vignette * (((x - W / 2) / (W / 2)) ** 2 + ((y - H * 0.45) / H) ** 2)
    base = base * np.clip(vig, 0.4, 1)
    tone = np.clip(base, 0, 1.4)
    tone = 1 - np.exp(-tone * 1.9)                 # soft shoulder
    img = (np.clip(tone, 0, 1) * 255).astype(np.uint8)
    canvas = np.zeros((H, 512), np.uint8)
    canvas[:, :W] = img
    canvas[:, W:] = img[:, W - 1:W]
    (OUT / f"bg_{name}.bin").write_bytes(b"CFBG" + struct.pack("<HHHH", 512, H, W, HORIZON) + canvas.tobytes())
    Image.fromarray(tint(img, (40, 120, 255)), "RGB").save(HERE / "cache" / f"bg_{name}.png")
    return img


def fractal(h, w, octaves=5, seed=0):
    r = np.random.default_rng(seed)
    out = np.zeros((h, w), np.float32)
    amp, tot = 1.0, 0.0
    for o in range(octaves):
        s = 2 ** (o + 2)
        small = r.random((s, s * 2)).astype(np.float32)
        up = np.asarray(Image.fromarray((small * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC), np.float32) / 255
        out += up * amp
        tot += amp
        amp *= 0.55
    return out / tot


def gen_bg_aqua():
    y = np.arange(H, dtype=np.float32)[:, None]
    x = np.arange(W, dtype=np.float32)[None, :]
    base = np.zeros((H, W), np.float32) + 0.05 + 0.30 * np.clip(1 - y / (H * 0.75), 0, 1) ** 1.6   # surface light
    # the surface, rippling, at the very top
    rip = (np.sin(x / 9 + np.sin(y / 5) * 1.5) * np.sin(x / 23 - y / 4) + 1) / 2
    base += 0.35 * rip * np.exp(-y / 14)
    # god rays fanning down from above
    rays = np.zeros((H, W), np.float32)
    for k in range(14):
        cx = rng.uniform(40, W - 40)
        ang = rng.uniform(-0.35, 0.35)
        wdt = rng.uniform(6, 22)
        d = np.abs((x - cx) - (y + 30) * ang) / (wdt * (1 + y / H))
        rays += np.exp(-d ** 2) * rng.uniform(0.3, 1.0) * np.exp(-y / rng.uniform(90, 200))
    base += 0.22 * blur(rays, 3)
    # sea bed with caustics below the horizon
    caus = np.abs(np.sin(x / 11 + np.sin(y / 7) * 2) + np.sin(y / 6 + np.sin(x / 13) * 2)) / 2
    caus = blur(caus.astype(np.float32), 1.0) ** 3
    bed = np.clip((y - HORIZON) / 40, 0, 1)
    base += bed * (0.06 + 0.12 * caus) * np.exp(-(y - HORIZON) / 90)
    base += 0.25 * np.exp(-((y - HORIZON) / 10) ** 2) * np.exp(-((x - W / 2) / 240) ** 2)
    # drifting specks
    for _ in range(120):
        px, py = int(rng.uniform(0, W)), int(rng.uniform(0, H))
        base[py, px] += rng.uniform(0.1, 0.4)
    return save_bg("aqua", blur(base, 0.6), 0.5)


def gen_bg_aurora():
    y = np.arange(H, dtype=np.float32)[:, None]
    x = np.arange(W, dtype=np.float32)[None, :]
    sky = 0.02 + 0.16 * np.clip(1 - (HORIZON - y) / HORIZON, 0, 1) ** 2.5
    base = np.broadcast_to(np.where(y < HORIZON, sky, 0), (H, W)).astype(np.float32)
    # a faint aurora glow baked in (the moving curtains are drawn on top)
    glow = np.exp(-((y - (70 + 25 * np.sin(x / 70))) / 28) ** 2) * (0.5 + 0.5 * np.sin(x / 45 + 1))
    base += 0.12 * glow * (y < HORIZON)
    # stars
    stars = np.zeros((H, W), np.float32)
    for _ in range(260):
        px, py = int(rng.uniform(0, W)), int(rng.uniform(0, HORIZON - 25) ** 1.0)
        stars[py, px] = rng.uniform(0.25, 1.0) ** 2
    base += stars + 0.5 * blur(stars, 1.2)
    # mountains
    ridge = HORIZON - 8 - 22 * fractal(1, W, 4, 3)[0] - 10 * np.abs(np.sin(x[0] / 60))
    mount = y >= ridge[None, :]
    base = np.where(mount & (y < HORIZON), 0.015 + 0.05 * np.exp(-(y - ridge[None, :]) / 3), base)
    # the lake: the sky upside down, darker, streaked
    refl = np.zeros_like(base)
    m = base[:HORIZON][::-1]
    n = min(H - HORIZON, m.shape[0])
    refl[HORIZON:HORIZON + n] = m[:n]
    refl = np.asarray(Image.fromarray(np.clip(refl * 255, 0, 255).astype(np.uint8)).resize((W // 4, H))
                      .resize((W, H), Image.BILINEAR), np.float32) / 255
    base = np.where(y >= HORIZON, refl * 0.45 * np.exp(-(y - HORIZON) / 120), base)
    base += 0.3 * np.exp(-((y - HORIZON) / 1.3) ** 2) * np.exp(-((x - W / 2) / 300) ** 2)
    return save_bg("aurora", base, 0.35)


def gen_bg_space():
    y = np.arange(H, dtype=np.float32)[:, None]
    x = np.arange(W, dtype=np.float32)[None, :]
    neb = fractal(H, W, 6, 9)
    mask = np.exp(-(((x - W * 0.62) / 210) ** 2 + ((y - H * 0.38) / 120) ** 2))
    band = np.exp(-(((y - H * 0.55) - (x - W / 2) * -0.35) / 45) ** 2)
    base = (np.clip(neb - 0.38, 0, 1) * 1.6) * (0.65 * mask + 0.35 * band) * 0.9
    base = np.broadcast_to(base + 0.03, (H, W)).astype(np.float32)
    stars = np.zeros((H, W), np.float32)
    for _ in range(420):
        px, py = int(rng.uniform(0, W)), int(rng.uniform(0, H))
        stars[py, px] = rng.uniform(0.2, 1.0) ** 3
    for _ in range(10):
        px, py = int(rng.uniform(0, W)), int(rng.uniform(0, H * 0.6))
        stars[py, px] = 1.5
    base += stars + 0.6 * blur(stars, 1.5)
    return save_bg("space", base, 0.3)


def tint(gray, color):
    """same ramp the PSP builds: black -> colour (at 180) -> white"""
    g = gray.astype(np.float32)[..., None] / 255
    c = np.array(color, np.float32)[None, None, :] / 255
    k = 180 / 255
    lo = c * (g / k)
    hi = c + (1 - c) * ((g - k) / (1 - k))
    return (np.where(g < k, lo, hi) * 255).clip(0, 255).astype(np.uint8)


# --------------------------------------------------------------------------
# sprite atlas
# --------------------------------------------------------------------------

AW, AH = 512, 512


# ---------------------------------------------------------------- logos

def wordmark(text, font_file, height, stretch=1.0, shear=0.0, top=(255, 255, 255), bottom=(200, 204, 214),
             spacing=0.0, edge=(40, 44, 54)):
    """text as a logo: gradient fill, thin dark edge, optional italic shear; cropped, `height` px tall"""
    SS = 8
    f = F(font_file, height * SS)
    d0 = ImageDraw.Draw(Image.new("L", (1, 1)))
    widths = [d0.textlength(ch, font=f) for ch in text]
    tw = int(sum(widths) + spacing * height * SS * (len(text) - 1)) + height * SS
    mask = Image.new("L", (tw, int(height * SS * 1.6)), 0)
    d = ImageDraw.Draw(mask)
    x = height * SS * 0.3
    for ch, w in zip(text, widths):
        d.text((x, height * SS * 0.1), ch, font=f, fill=255)
        x += w + spacing * height * SS
    if shear:
        mask = mask.transform(mask.size, Image.AFFINE, (1, shear, -shear * mask.size[1] * 0.5, 0, 1, 0), Image.BICUBIC)
    bbox = mask.getbbox()
    mask = mask.crop(bbox)
    mask = mask.resize((int(mask.size[0] * stretch), mask.size[1]), Image.LANCZOS)
    h = mask.size[1]
    grad = Image.fromarray(np.stack([np.linspace(top[i], bottom[i], h)[:, None].repeat(mask.size[0], 1)
                                     for i in range(3)], -1).astype(np.uint8), "RGB")
    outline = mask.filter(ImageFilter.MaxFilter(SS // 2 * 2 + 1))
    img = Image.new("RGBA", mask.size, edge + (0,))
    img.putalpha(outline)
    img.paste(grad, (0, 0), mask)
    img = img.crop((0, 0) + img.size)
    out_h = height
    return img.resize((max(1, round(img.size[0] * out_h / img.size[1])), out_h), Image.LANCZOS)


def _fit(rgba, height):
    """crop to the logo and scale to `height`, filtering in premultiplied alpha (no dark fringes)"""
    rgba = rgba.crop(rgba.getbbox())
    w = max(1, round(rgba.size[0] * height / rgba.size[1]))
    return rgba.convert("RGBa").resize((w, height), Image.LANCZOS).convert("RGBA")


def _drop_specks(alpha, keep=0.03):
    """removes small separate bits (the (R) mark) from an alpha mask"""
    from scipy import ndimage
    lab, n = ndimage.label(alpha > 0.25)
    if n < 2:
        return alpha
    sizes = ndimage.sum(np.ones_like(alpha), lab, range(1, n + 1))
    small = [i + 1 for i, s in enumerate(sizes) if s < keep * sizes.max()]
    grow = ndimage.binary_dilation(np.isin(lab, small), iterations=3)
    return np.where(grow, 0, alpha)


def logo_gameboy(height):
    """your GAME BOY logo (blue letters, grey outline) cut out of its black background"""
    a = np.asarray(Image.open(ROOT / "art" / "logo_gameboy_src.png").convert("RGB"), np.float32).copy()
    if a.shape[:2] == (400, 400):
        # the (R) mark sits inside the outline by the Y: paint it over with the outline grey
        yy, xx = np.mgrid[0:400, 0:400]
        spot = ((xx - 373) ** 2 + (yy - 228) ** 2 <= 8.5 ** 2) & (a.max(axis=2) > 60)
        a[spot] = (168, 168, 170)
    alpha = np.clip(a.max(axis=2) / 150.0, 0, 1)
    rgb = np.clip(a / np.maximum(alpha, 1e-3)[..., None], 0, 255)
    out = np.dstack([rgb, alpha * 255]).astype(np.uint8)
    return _fit(Image.fromarray(out, "RGBA"), height)


def logo_nintendo(height):
    """your Nintendo logo, red, cut out of its white background"""
    a = np.asarray(Image.open(ROOT / "art" / "logo_nintendo_src.png").convert("RGB"), np.float32)
    alpha = np.clip((255 - a[..., 1]) / (255 - 28), 0, 1)
    alpha = np.where(alpha < 0.08, 0, alpha)          # the faint grey bands around it
    red = np.zeros_like(a)
    red[..., 0], red[..., 1], red[..., 2] = 235, 30, 22
    out = np.dstack([red, alpha * 255]).astype(np.uint8)
    return _fit(Image.fromarray(out, "RGBA"), height)


def logo_psp(height):
    """your PSP line logo, cut out of its grey background. Its navy lines are about 2 px
    in the original: thickened a little and brightened so they read on the dark tabs."""
    src = Image.open(ROOT / "art" / "logo_psp_src.png").convert("L")
    big = src.resize((src.size[0] * 4, src.size[1] * 4), Image.LANCZOS)
    a = np.asarray(big, np.float32)
    alpha = np.clip((200 - a) / 120.0, 0, 1)
    m = Image.fromarray((alpha * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))
    alpha = np.asarray(m, np.float32) / 255
    h = alpha.shape[0]
    g = np.linspace(0, 1, h)[:, None]
    top, bot = np.array([120, 175, 255]), np.array([45, 110, 255])
    rgb = (top[None, None, :] * (1 - g[..., None]) + bot[None, None, :] * g[..., None]) * np.ones((1, alpha.shape[1], 1))
    out = np.dstack([rgb, alpha * 255]).astype(np.uint8)
    return _fit(Image.fromarray(out, "RGBA"), height)


def logo_ps1(height):
    src = Image.open(ROOT / "art" / "tab_ps1.png").convert("RGBA")
    src = src.crop(src.getbbox())
    return src.resize((max(1, round(src.size[0] * height / src.size[1])), height), Image.LANCZOS)


def emblem(size, color=None):
    """the Cover Flow mark: a row of cases, the middle one facing you, the others turned
    towards it, standing on a reflective floor. White, tinted when drawn."""
    SS = 4
    S = size * SS
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    floor = S * 0.78

    def quad(pts, top_b, bot_b, header=False, gloss=False):
        layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
        mask = Image.new("L", (S, S), 0)
        ImageDraw.Draw(mask).polygon(pts, fill=255)
        ys = [p[1] for p in pts]
        y0, y1 = min(ys), max(ys)
        g = np.clip((np.arange(S)[:, None] - y0) / max(1, y1 - y0), 0, 1)
        shade = (top_b + (bot_b - top_b) * g) * np.ones((1, S))
        rgb = np.dstack([shade * 255] * 3).clip(0, 255).astype(np.uint8)
        layer.paste(Image.fromarray(rgb, "RGB"), (0, 0), mask)
        if header:      # the dark band at the top of a game case
            band = Image.new("L", (S, S), 0)
            ImageDraw.Draw(band).rectangle((0, y0, S, y0 + (y1 - y0) * 0.11), fill=255)
            band = Image.fromarray(np.minimum(np.asarray(band), np.asarray(mask)))
            layer.paste((28, 30, 36, 255), (0, 0), band)
        if gloss:       # a diagonal shine across the plastic
            gl = Image.new("L", (S, S), 0)
            xs = [p[0] for p in pts]
            x0, x1 = min(xs), max(xs)
            ImageDraw.Draw(gl).polygon([(x0 + (x1 - x0) * 0.55, y0), (x1, y0), (x1, y0 + (y1 - y0) * 0.35),
                                        (x0 + (x1 - x0) * 0.15, y1)], fill=70)
            gl = Image.fromarray(np.minimum(np.asarray(gl), np.asarray(mask)))
            layer.paste((255, 255, 255, 255), (0, 0), gl)
        rim = mask.filter(ImageFilter.FIND_EDGES).filter(ImageFilter.MaxFilter(3))
        layer.paste((255, 255, 255, 255), (0, 0), rim)
        img.alpha_composite(layer)

    h = S * 0.56
    w = h * 0.6
    cx = S / 2
    # side cases: trapezoids, the outer edge shorter (turned away)
    for side in (-1, 1):
        for k, (off, sw, near_h, far_h, br) in enumerate(((0.36, 0.11, 0.86, 0.70, 0.55), (0.25, 0.13, 0.92, 0.76, 0.72))):
            xn = cx + side * S * off             # edge nearer the middle... drawn outer first
            xf = xn + side * S * sw
            inner, outer = (xn, xf) if side > 0 else (xf, xn)
            hi_near, hi_far = h * near_h, h * far_h
            pts_near_top = floor - hi_near
            pts = [(xn, floor - hi_near), (xf, floor - hi_far), (xf, floor), (xn, floor)] if side > 0 else                   [(xf, floor - hi_far), (xn, floor - hi_near), (xn, floor), (xf, floor)]
            # the outer case of each side sits further out, smaller: swap order for overlap
            quad(pts, br, br * 0.55)
    quad([(cx - w / 2, floor - h), (cx + w / 2, floor - h), (cx + w / 2, floor), (cx - w / 2, floor)],
         1.0, 0.72, header=True, gloss=True)
    # reflection
    top = img.crop((0, 0, S, int(floor)))
    refl = top.transpose(Image.FLIP_TOP_BOTTOM).crop((0, 0, S, S - int(floor)))
    fade = np.linspace(0.38, 0, refl.size[1])[:, None] * np.ones((1, S))
    ra = (np.asarray(refl)[..., 3] * fade).astype(np.uint8)
    refl.putalpha(Image.fromarray(ra))
    img.alpha_composite(refl, (0, int(floor)))
    img = img.resize((size, size), Image.LANCZOS)
    if color:
        a = np.asarray(img).astype(np.float32)
        a[..., :3] *= np.array(color, np.float32) / 255
        img = Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA")
    return img


def app_logo(height=56):
    """emblem + "Cover Flow" wordmark, white (tinted at draw)"""
    em = emblem(height)
    wm = wordmark("Cover Flow", "InterDisplay-Bold.otf", int(height * 0.42), top=(255, 255, 255),
                  bottom=(225, 230, 240), edge=(0, 0, 0))
    out = Image.new("RGBA", (em.size[0] + wm.size[0] + 8, height), (0, 0, 0, 0))
    out.alpha_composite(em, (0, 0))
    out.alpha_composite(wm, (em.size[0] + 6, int(height * 0.40 - wm.size[1] / 2)))
    return out


def shaft(w=24, h=128):
    yy, xx = np.mgrid[0:h, 0:w]
    a = np.exp(-((xx - (w - 1) / 2) / (w * 0.28)) ** 2) * np.clip(1 - yy / h, 0, 1) ** 1.3
    return white_alpha(Image.fromarray((a * 255).astype(np.uint8)))


def ring(size=16):
    im, S = ss(size, size)
    d = ImageDraw.Draw(im)
    d.ellipse((S, S, size * S - S, size * S - S), outline=255, width=int(1.4 * S))
    d.ellipse((size * S * 0.28, size * S * 0.22, size * S * 0.45, size * S * 0.38), fill=255)
    return white_alpha(down(im, size, size))


# The UMD, as it really looks: a white shell, round on top and square at the bottom, with a
# big round window; inside it the printed disc (the game's art, drawn by the PSP), a white
# hub with the UMD mark, and the PSP logo embossed in the bottom-left corner.
# 128 x 128 sprites. Keep in step with UMD_* in src/flow.c.
UMD_S = 128
UMD_DISC_R = 59                 # disc window radius, centred at (64, 64)


def umd_shape(draw, S, fill):
    """the shell outline: a half circle on top, a square below with small round corners"""
    W = UMD_S * S
    r = 6 * S
    draw.pieslice((0, 0, W, W), 180, 360, fill=fill)
    draw.rectangle((0, W / 2, W, W - r), fill=fill)
    draw.rectangle((r, W - r, W - r, W), fill=fill)
    draw.pieslice((0, W - 2 * r, 2 * r, W), 90, 180, fill=fill)
    draw.pieslice((W - 2 * r, W - 2 * r, W, W), 0, 90, fill=fill)


def umd_shell():
    """white plastic around the disc window, PSP logo embossed bottom left, the notch bottom right"""
    S = 4
    W = UMD_S * S
    shape = Image.new("L", (W, W), 0)
    umd_shape(ImageDraw.Draw(shape), S, 255)
    hole = Image.new("L", (W, W), 0)
    c, r = W / 2, UMD_DISC_R * S
    ImageDraw.Draw(hole).ellipse((c - r, c - r, c + r, c + r), fill=255)
    alpha = np.minimum(np.asarray(shape, np.float32), 255 - np.asarray(hole, np.float32))
    y = np.linspace(0, 1, W)[:, None]
    x = np.linspace(0, 1, W)[None, :]
    body = 246 - 22 * y - 6 * x
    img = Image.fromarray(np.dstack([body, body, body + 3]).clip(0, 255).astype(np.uint8), "RGB").convert("RGBA")
    d = ImageDraw.Draw(img)
    # the moulded lip round the window: a soft shadow ring
    for k, col in ((5, (205, 207, 212)), (3, (186, 188, 194)), (1, (150, 152, 158))):
        d.ellipse((c - r - k * S, c - r - k * S, c + r + k * S, c + r + k * S), outline=col, width=2 * S)
    # the PSP logo, embossed (from your PSP logo, light grey)
    logo = Image.open(ROOT / "art" / "logo_psp_src.png").convert("L")
    a = np.clip((200 - np.asarray(logo, np.float32)) / 120, 0, 1)
    m = Image.fromarray((a * 255).astype(np.uint8)).crop(Image.fromarray((a * 255).astype(np.uint8)).getbbox())
    m = m.resize((m.size[0] * 2, m.size[1] * 2), Image.LANCZOS).filter(ImageFilter.MaxFilter(5))
    lw = 30 * S
    m = m.resize((lw, max(1, round(m.size[1] * lw / m.size[0]))), Image.LANCZOS)
    img.paste((168, 170, 176), (5 * S, W - 12 * S), m)
    img.paste((255, 255, 255), (5 * S + S // 2, W - 12 * S + S // 2), m.point(lambda v: v // 3))
    # the notch on the right
    d.rounded_rectangle((W - 17 * S, W - 13 * S, W - 6 * S, W - 6 * S), radius=3 * S, fill=(214, 216, 221),
                        outline=(176, 178, 184), width=S)
    # outer edge
    rim = shape.filter(ImageFilter.FIND_EDGES).filter(ImageFilter.MaxFilter(5))
    img.paste((175, 177, 184), (0, 0), rim)
    img.putalpha(Image.fromarray(alpha.astype(np.uint8)))
    return img.convert("RGBa").resize((UMD_S, UMD_S), Image.LANCZOS).convert("RGBA")


def umd_solid():
    """the whole shell shape, white: drawn grey behind the front to give it thickness"""
    S = 4
    shape = Image.new("L", (UMD_S * S, UMD_S * S), 0)
    umd_shape(ImageDraw.Draw(shape), S, 255)
    return white_alpha(shape.resize((UMD_S, UMD_S), Image.LANCZOS))


def umd_ring():
    """laid over the printed disc: darker towards the rim, a thin edge, a little shine"""
    N = 128
    yy, xx = np.mgrid[0:N, 0:N]
    rr = np.sqrt((xx - 63.5) ** 2 + (yy - 63.5) ** 2) / 63.5
    shade = np.clip((rr - 0.72) / 0.28, 0, 1) ** 2 * 120
    edge = np.exp(-((rr - 0.985) / 0.015) ** 2) * 200
    a = np.clip(np.maximum(shade, edge), 0, 255) * (rr <= 1.0)
    dark = Image.fromarray(np.dstack([np.zeros((N, N))] * 3 + [a]).astype(np.uint8), "RGBA")
    # shine: a soft crescent upper left
    shine = np.exp(-(((xx - 40) ** 2 + (yy - 34) ** 2) / 900.0)) * 70 * (rr < 0.95)
    lit = Image.fromarray(np.dstack([np.full((N, N), 255)] * 3 + [shine]).astype(np.uint8), "RGBA")
    dark.alpha_composite(lit)
    return dark


def umd_hub():
    """the white centre of the label with the UMD mark in blue"""
    S = 4
    N = 64 * S
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse((0, 0, N - 1, N - 1), fill=(250, 250, 252, 255))
    d.ellipse((S * 2, S * 2, N - 1 - S * 2, N - 1 - S * 2), outline=(222, 224, 230, 255), width=S)
    blue = (34, 104, 196, 255)
    d.text((N / 2, N * 0.44), "UMD", font=F("Inter-Medium.otf", 22 * S), fill=blue, anchor="mm")
    d.text((N / 2, N * 0.68), "UNIVERSAL MEDIA DISC", font=F("Inter-Medium.otf", int(4.6 * S)), fill=blue, anchor="mm")
    return img.resize((64, 64), Image.LANCZOS)


def umd_front():
    """everything on the UMD's face that is the same for every game, in one picture: the
    white shell, the rim shading and shine over the disc, and the white UMD hub. The PSP
    draws the game's disc art first and this over it: two layers instead of six."""
    N = UMD_S
    front = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d0 = 2 * UMD_DISC_R
    front.alpha_composite(umd_ring().resize((d0, d0), Image.LANCZOS), (N // 2 - UMD_DISC_R, N // 2 - UMD_DISC_R))
    # the plastic's shine over the disc (it was a separate pass)
    yy, xx = np.mgrid[0:N, 0:N]
    rr = np.sqrt((xx - 63.5) ** 2 + (yy - 63.5) ** 2)
    band = np.exp(-(((xx + yy) / N - 0.62) / 0.16) ** 2) * 46 + np.exp(-(((xx + yy) / N - 1.0) / 0.05) ** 2) * 20
    band *= (rr < UMD_DISC_R) * np.clip(1 - yy / N * 1.3, 0, 1)
    front.alpha_composite(Image.fromarray(np.dstack([np.full((N, N), 255)] * 3 + [band]).astype(np.uint8), "RGBA"))
    hub_r = int(UMD_DISC_R * 0.42 + 0.5)
    front.alpha_composite(umd_hub().resize((2 * hub_r, 2 * hub_r), Image.LANCZOS), (N // 2 - hub_r, N // 2 - hub_r))
    front.alpha_composite(umd_shell())
    return front


def write_umd_texture():
    """data/ui/umd.bin: "CFUM", u16 w, h, u8 levels, 3 pad, then RGBA levels (128, 64, 32)"""
    front = umd_front()
    levels = [front]
    for s in (64, 32):
        levels.append(front.convert("RGBa").resize((s, s), Image.LANCZOS).convert("RGBA"))
    out = bytearray(b"CFUM" + struct.pack("<HHB3x", UMD_S, UMD_S, len(levels)))
    for im in levels:
        out += np.asarray(im, np.uint8).tobytes()
    (OUT / "umd.bin").write_bytes(out)
    front.save(HERE / "cache" / "umd_front.png")


def umd_label():
    """the white name plate under the disc"""
    S = 4
    W, H = 128, 22
    img = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, W * S - 1, H * S - 1), radius=6 * S, fill=(244, 245, 248, 255),
                        outline=(178, 180, 188, 255), width=S)
    g = Image.fromarray((np.linspace(255, 226, H * S)[:, None] * np.ones((1, W * S))).astype(np.uint8))
    shade = Image.merge("RGBA", (g, g, g, img.getchannel("A")))
    img = Image.composite(shade, img, Image.fromarray((np.asarray(img.getchannel("A")) > 0).astype(np.uint8) * 90))
    return img.resize((W, H), Image.LANCZOS)


class Atlas:
    def __init__(self):
        self.im = Image.new("RGBA", (AW, AH), (0, 0, 0, 0))
        self.items = []
        self.rects = []

    def add(self, name, img):
        self.items.append((name, img))

    def pack(self):
        """shelf-pack tallest first; rects keep the order sprites were added in"""
        placed = {}
        x = y = shelf = 0
        for name, img in sorted(self.items, key=lambda it: -it[1].size[1]):
            w, h = img.size
            if x + w > AW:
                x, y, shelf = 0, y + shelf + 2, 0
            assert y + h <= AH, "sprite atlas full"
            self.im.paste(img, (x, y))
            placed[name] = (x, y, w, h)
            x += w + 2
            shelf = max(shelf, h)
        self.rects = [(n, *placed[n]) for n, _ in self.items]


def ss(w, h, S=4):
    """supersampled canvas helper"""
    return Image.new("L", (w * S, h * S), 0), S


def down(im, w, h):
    return im.resize((w, h), Image.LANCZOS)


def white_alpha(a):
    im = Image.new("RGBA", a.size, (255, 255, 255, 0))
    im.putalpha(a)
    return im


def radial(size, power=2.0, core=0.0):
    c = (size - 1) / 2
    yy, xx = np.mgrid[0:size, 0:size]
    r = np.sqrt((xx - c) ** 2 + (yy - c) ** 2) / c
    a = np.clip(1 - r, 0, 1) ** power
    if core:
        a = np.maximum(a, np.clip(1 - r / core, 0, 1))
    return Image.fromarray((a * 255).astype(np.uint8), "L")


def rounded(w, h, r, outline=0.0):
    im, S = ss(w, h)
    d = ImageDraw.Draw(im)
    if outline:
        d.rounded_rectangle((0, 0, w * S - 1, h * S - 1), r * S, fill=255)
        o = int(outline * S)
        d.rounded_rectangle((o, o, w * S - 1 - o, h * S - 1 - o), max(1, (r - outline) * S), fill=0)
    else:
        d.rounded_rectangle((0, 0, w * S - 1, h * S - 1), r * S, fill=255)
    return down(im, w, h)


def icon(kind, size=16, stroke=1.9):
    im, S = ss(size, size)
    d = ImageDraw.Draw(im)
    s = size * S
    m = 3.2 * S
    st = int(stroke * S)
    if kind == "cross":
        d.line((m, m, s - m, s - m), fill=255, width=st)
        d.line((m, s - m, s - m, m), fill=255, width=st)
    elif kind == "circle":
        d.ellipse((m - S, m - S, s - m + S, s - m + S), outline=255, width=st)
    elif kind == "triangle":
        d.polygon([(s / 2, m - 0.5 * S), (s - m + S, s - m), (m - S, s - m)], outline=255, width=st)
    elif kind == "square":
        d.rectangle((m - 0.5 * S, m - 0.5 * S, s - m + 0.5 * S, s - m + 0.5 * S), outline=255, width=st)
    return down(im, size, size)


def glass_shape(kind, size=56):
    """outline shape with a soft inner glow and a bright edge: tinted at draw time"""
    im, S = ss(size, size)
    d = ImageDraw.Draw(im)
    s = size * S
    m = 8 * S
    w = int(5 * S)
    if kind == "triangle":
        d.polygon([(s / 2, m), (s - m, s - m * 1.1), (m, s - m * 1.1)], outline=255, width=w)
    elif kind == "circle":
        d.ellipse((m, m, s - m, s - m), outline=255, width=w)
    elif kind == "cross":
        d.line((m + w, m + w, s - m - w, s - m - w), fill=255, width=int(w * 1.3))
        d.line((m + w, s - m - w, s - m - w, m + w), fill=255, width=int(w * 1.3))
    elif kind == "square":
        d.rectangle((m + 2 * S, m + 2 * S, s - m - 2 * S, s - m - 2 * S), outline=255, width=w)
    a = down(im, size, size)
    halo = a.filter(ImageFilter.GaussianBlur(3))
    arr = np.maximum(np.asarray(a, np.float32) * 0.9, np.asarray(halo, np.float32) * 0.8)
    return white_alpha(Image.fromarray(arr.clip(0, 255).astype(np.uint8)))


def spine(text, w=20, h=200, top_band=None, font_px=12):
    im = Image.new("RGBA", (h, w), (10, 10, 12, 255))
    d = ImageDraw.Draw(im)
    if top_band:
        d.rectangle((0, 0, 46, w), fill=top_band)
    d.text((8, w / 2), text, font=F("InterDisplay-ExtraBold.otf", font_px), fill=(240, 240, 240, 255), anchor="lm")
    d.line((0, 0, h, 0), fill=(60, 60, 64, 255))
    d.line((0, w - 1, h, w - 1), fill=(60, 60, 64, 255))
    return im.rotate(-90, expand=True)


def hinge(w=16, h=128):
    a = np.zeros((h, w, 4), np.uint8)
    xs = np.linspace(0, 1, w)
    shade = (30 + 40 * np.sin(xs * math.pi) ** 2).astype(np.uint8)
    a[..., 0] = a[..., 1] = a[..., 2] = shade[None, :]
    a[..., 3] = 255
    for yv in range(0, h, 4):        # moulded ridges
        a[yv, 2:w - 2, :3] = np.minimum(a[yv, 2:w - 2, :3].astype(int) + 35, 255)
    a[:, -1, :3] = 90
    return Image.fromarray(a, "RGBA")


def sheen(size=64):
    yy, xx = np.mgrid[0:size, 0:size] / (size - 1)
    band = np.exp(-((xx + yy - 0.55) / 0.16) ** 2) * 0.9 + np.exp(-((xx + yy - 0.95) / 0.05) ** 2) * 0.35
    top = np.clip(1 - yy * 2.2, 0, 1) * 0.35
    a = np.clip(band + top, 0, 1)
    return white_alpha(Image.fromarray((a * 255).astype(np.uint8)))


def shadow(w=64, h=24):
    yy, xx = np.mgrid[0:h, 0:w]
    r = ((xx - (w - 1) / 2) / (w / 2)) ** 2 + ((yy - (h - 1) / 2) / (h / 2)) ** 2
    a = np.clip(1 - r, 0, 1) ** 1.6
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    im.putalpha(Image.fromarray((a * 255).astype(np.uint8)))
    return im


def glow_line(w=128, h=16):
    yy, xx = np.mgrid[0:h, 0:w]
    v = np.exp(-((yy - (h - 1) / 2) / 2.2) ** 2) * 0.6 + np.exp(-((yy - (h - 1) / 2) / 0.8) ** 2)
    hfade = np.sin(np.clip(xx / (w - 1), 0, 1) * math.pi) ** 1.3
    return white_alpha(Image.fromarray((np.clip(v * hfade, 0, 1) * 255).astype(np.uint8)))


def gen_sprites():
    at = Atlas()
    at.add("white", Image.new("RGBA", (8, 8), (255, 255, 255, 255)))
    at.add("dot", white_alpha(radial(32, 2.2)))
    at.add("spark", white_alpha(radial(12, 1.2, core=0.25)))
    at.add("glowline", glow_line())
    at.add("pill", white_alpha(rounded(32, 24, 11.5)))
    at.add("pill_line", white_alpha(rounded(32, 24, 11.5, outline=1.3)))
    at.add("badge_line", white_alpha(rounded(24, 14, 4, outline=1.1)))
    at.add("panel", white_alpha(rounded(32, 32, 9)))
    at.add("panel_line", white_alpha(rounded(32, 32, 9, outline=1.0)))
    for k in ("cross", "circle", "triangle", "square"):
        at.add("btn_" + k, white_alpha(icon(k)))
    for k in ("triangle", "circle", "cross", "square"):
        at.add("glass_" + k, glass_shape(k))
    at.add("spine_psp", spine("PSP", font_px=13))
    at.add("spine_ps1", spine("PlayStation", font_px=11))
    at.add("hinge", hinge())
    at.add("sheen", sheen())
    at.add("shadow", shadow())
    at.add("shaft", shaft())
    at.add("ring", ring())
    at.add("logo_psp", logo_psp(12))
    at.add("logo_ps1", logo_ps1(19))
    at.add("logo_gb", logo_gameboy(15))
    at.add("logo_nes", logo_nintendo(15))
    at.add("logo_app", app_logo(56))
    at.add("umd_label", umd_label())
    at.pack()
    a = np.asarray(at.im, np.uint8)
    (OUT / "sprites.bin").write_bytes(b"CFSP" + struct.pack("<HH", AW, AH) + a.tobytes())
    at.im.save(HERE / "cache" / "sprites.png")
    lines = ["/* generated by tools/gen_assets.py - sprite rectangles in data/ui/sprites.bin */",
             "#ifndef SPRITES_H", "#define SPRITES_H", ""]
    for i, (n, x, y, w, h) in enumerate(at.rects):
        lines.append(f"#define SPR_{n.upper():12} {i}")
    lines += ["", f"#define SPR_COUNT {len(at.rects)}", "",
              "static const unsigned short sprite_rects[SPR_COUNT][4] = {"]
    for n, x, y, w, h in at.rects:
        lines.append(f"    {{{x}, {y}, {w}, {h}}}, /* {n} */")
    lines += ["};", "", "#endif", ""]
    (ROOT / "src" / "sprites.h").write_text("\n".join(lines), "utf-8")


# --------------------------------------------------------------------------
# XMB icon / background, default covers
# --------------------------------------------------------------------------

def find_cover(word, plat="psp"):
    idx = (ROOT / "data" / "games.idx").read_text("cp1252").splitlines()
    for ln in idx[2:]:
        f = ln.split("\t")
        if f[0] == plat and word.lower() in f[5].lower() and f[3] != "-":
            return ROOT / "data" / "covers" / f[3]
    return None


def cvr_image(path):
    import cvr_sheet
    return cvr_sheet.read_cvr(path)[0]


def gen_xmb(gray):
    """ICON0 (the XMB icon: the Cover Flow logo), PIC0 (title card) and PIC1 (background)"""
    blue = (40, 120, 255)
    bg = Image.fromarray(tint(gray, blue), "RGB")
    bg.save(ROOT / "assets" / "PIC1.PNG")
    # ICON0, 144x80: the stage, the emblem and the name
    icon = bg.resize((150, 85), Image.LANCZOS).crop((3, 3, 147, 83)).convert("RGBA")
    shade = Image.new("RGBA", icon.size, (0, 0, 0, 70))
    icon.alpha_composite(shade)
    glow = Image.new("L", icon.size, 0)
    ImageDraw.Draw(glow).ellipse((28, 2, 116, 70), fill=120)
    glow = glow.filter(ImageFilter.GaussianBlur(14))
    icon.paste((90, 160, 255), (0, 0), glow)
    em = emblem(52, color=(225, 236, 255))
    icon.alpha_composite(em, (46, 2))
    wm = wordmark("COVER FLOW", "InterDisplay-ExtraBold.otf", 13, stretch=1.0, spacing=0.08,
                  top=(255, 255, 255), bottom=(190, 210, 245), edge=(10, 20, 45))
    icon.alpha_composite(wm, ((144 - wm.size[0]) // 2, 58))
    psp = wordmark("PSP", "InterDisplay-ExtraBold.otf", 7, stretch=1.4, spacing=0.06,
                   top=(150, 190, 255), bottom=(110, 150, 230), edge=(10, 20, 45))
    icon.alpha_composite(psp, ((144 - psp.size[0]) // 2, 72))
    icon.convert("RGB").save(ROOT / "assets" / "ICON0.PNG")
    # PIC0, 310x180, drawn by the XMB over PIC1: the logo and what it plays
    pic0 = Image.new("RGBA", (310, 180), (0, 0, 0, 0))
    big = emblem(96, color=(230, 240, 255))
    pic0.alpha_composite(big, (107, 4))
    wm = wordmark("Cover Flow", "InterDisplay-Bold.otf", 30, top=(255, 255, 255), bottom=(205, 220, 250), edge=(0, 10, 40))
    pic0.alpha_composite(wm, ((310 - wm.size[0]) // 2, 102))
    d = ImageDraw.Draw(pic0)
    d.text((155, 150), "PSP  ·  PS1  ·  GAME BOY  ·  NES", font=F("Inter-SemiBold.otf", 13),
           fill=(200, 215, 245, 255), anchor="mm")
    pic0.save(ROOT / "assets" / "PIC0.PNG")


def gen_defaults():
    dd = ROOT / "data" / "covers" / "default"
    dd.mkdir(parents=True, exist_ok=True)
    for plat in ("psp", "ps1", "gba", "gb", "gbc", "nes"):
        img = bc.gen_cover({"plat": plat, "title": " "})
        bc.write_cvr(dd / f"{plat}.cvr", img, plat)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    (ROOT / "assets").mkdir(exist_ok=True)
    gen_fonts()
    gray = gen_bg()
    gen_bg_aqua()
    gen_bg_aurora()
    gen_bg_space()
    (OUT / "bg.bin").unlink(missing_ok=True)
    gen_sprites()
    write_umd_texture()
    gen_xmb(gray)
    gen_defaults()
    print("assets written to", OUT)


if __name__ == "__main__":
    main()

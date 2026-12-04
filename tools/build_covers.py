#!/usr/bin/env python3
r"""
Cover Flow PSP - cover pack builder (runs on a PC).

The PSP has no working Wi-Fi for this, so every cover is fetched on the PC,
converted into a ready-to-draw PSP texture, and copied to the memory stick
with the app. Run it again whenever you add games.

What it does, per game:
  PSP ISO/CSO/ZSO -> reads PSP_GAME/PARAM.SFO inside the image (disc serial)
  PSN / homebrew  -> reads PARAM.SFO inside the EBOOT.PBP
  PS1 EBOOT       -> reads PARAM.SFO inside the EBOOT.PBP (disc serial)
  GBA/GB/GBC      -> CRC32 of the ROM
  NES             -> CRC32 of the ROM (with and without the 16-byte iNES header)
then matches that against libretro's databases (exact), or the file name
against the boxart lists (fuzzy, with a safety threshold), downloads the
boxart and writes:

  data/covers/<platform>/<id>.cvr   RGB565 texture, see write_cvr()
  data/games.idx                    one line per game, read by the app
  covers_report.txt                 what matched, how, and what didn't

A game with no boxart (or no internet) gets a cover made from its own XMB
pictures (ICON0 + PIC1); PSP games made that way show as UMDs on the PSP.

This file is also the engine of "Cover Flow PSP Setup" (setup_gui.py).

Usage:
  python build_covers.py --psp-root E:\ --out E:\PSP\GAME\CoverFlowPSP\data
        a memory stick, scanned the way the PSP app does
  python build_covers.py --sources "my game folders.txt" --out <app folder>\data
        folders on a PC, one "platform  folder" a line (psp, ps1, gba, nes or hb;
        gba also takes .gb / .gbc, hb is a folder of homebrew game folders)
  python build_covers.py --add gba "D:\more roms" --out <app folder>\data
  python build_covers.py --snapshot setup_db.json.gz
        packs the databases for the Setup app
"""
import argparse, concurrent.futures as cf, difflib, gzip, io, json, os, re, struct, sys, time
import urllib.error, urllib.parse, urllib.request, zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont, PngImagePlugin

from PIL import ImageFile

PngImagePlugin.MAX_TEXT_CHUNK = 64 << 20     # some boxarts carry big metadata chunks
ImageFile.LOAD_TRUNCATED_IMAGES = True       # ...or a bad checksum in an optional chunk

HERE = Path(__file__).resolve().parent
RES = Path(getattr(sys, "_MEIPASS", HERE))   # bundled files, when packaged as the Setup app
CACHE = HERE / "cache"

THUMB_REPO = {
    "psp": "Sony_-_PlayStation_Portable", "ps1": "Sony_-_PlayStation",
    "gba": "Nintendo_-_Game_Boy_Advance", "gb": "Nintendo_-_Game_Boy",
    "gbc": "Nintendo_-_Game_Boy_Color", "nes": "Nintendo_-_Nintendo_Entertainment_System",
}

# Texture box each platform's cover is fitted into (width, height) and whether
# it's stretched to a fixed case shape (True) or keeps its own shape (False).
FIT = {
    "psp": ((128, 222), True),   # UMD keep-case insert, ~0.58:1
    "ps1": ((128, 128), True),   # jewel-case front insert, square
    "gba": ((128, 224), False),  # cardboard boxes keep their shape
    "gb":  ((128, 224), False),
    "gbc": ((128, 224), False),
    "nes": ((128, 224), False),
}

# the same extensions the PSP app looks for (src/library.c rom_plat)
ROM_EXT = {".gba": "gba", ".agb": "gba", ".gb": "gb", ".dmg": "gb", ".gbc": "gbc", ".cgb": "gbc",
           ".nes": "nes", ".fds": "nes"}
ISO_EXT = {".iso", ".cso", ".zso", ".jso", ".dax"}


# --------------------------------------------------------------------------
# reading game identities
# --------------------------------------------------------------------------

def parse_sfo(b):
    if len(b) < 20 or b[:4] != b"\0PSF":
        return {}
    _, _, kt, dt, n = struct.unpack_from("<4sIIII", b, 0)
    out = {}
    for i in range(n):
        ko, fmt, ln, mx, do = struct.unpack_from("<HHIII", b, 20 + i * 16)
        key = b[kt + ko:b.index(b"\0", kt + ko)].decode("latin1")
        raw = b[dt + do:dt + do + ln]
        if fmt == 0x0404:
            out[key] = struct.unpack("<I", raw[:4])[0]
        else:
            s = raw.split(b"\0")[0]
            try:
                s = s.decode("utf-8")
            except UnicodeDecodeError:            # older PS1 EBOOTs: Windows-1252 ("Castlevania™")
                s = s.decode("cp1252", "replace")
            # trademark signs and the like don't belong in a title
            out[key] = re.sub(r"[™®©�]", "", s).strip()
    return out


def lz4_block(src, max_out):
    """an LZ4 block (ZSO images), enough of it for the few sectors we read"""
    out, i, n = bytearray(), 0, len(src)
    while i < n and len(out) < max_out:
        tok = src[i]; i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]; i += 1; lit += b
                if b != 255:
                    break
        out += src[i:i + lit]; i += lit
        if i >= n:
            break
        off = src[i] | (src[i + 1] << 8); i += 2
        ml = tok & 15
        if ml == 15:
            while True:
                b = src[i]; i += 1; ml += b
                if b != 255:
                    break
        ml += 4
        start = len(out) - off
        if off >= ml:
            out += out[start:start + ml]
        else:
            for k in range(ml):
                out.append(out[start + k])
    return bytes(out[:max_out])


class SectorReader:
    """2048-byte sector reader over a plain ISO, a CSO (CISO v1) or a ZSO (ZISO, LZ4)."""

    def __init__(self, path):
        self.f = open(path, "rb")
        head = self.f.read(24)
        self.cso = head[:4] in (b"CISO", b"ZISO")
        self.lz4 = head[:4] == b"ZISO"
        if self.cso:
            _, hsize, total, bsize, ver, align = struct.unpack("<4sIQIBB", head[:22])
            self.bsize, self.align = bsize or 2048, align
            nblocks = (total + self.bsize - 1) // self.bsize
            self.f.seek(24)
            self.index = struct.unpack(f"<{nblocks + 1}I", self.f.read(4 * (nblocks + 1)))

    def _block(self, i):
        a, b = self.index[i], self.index[i + 1]
        pos, end = (a & 0x7FFFFFFF) << self.align, (b & 0x7FFFFFFF) << self.align
        self.f.seek(pos)
        data = self.f.read(end - pos)
        if a & 0x80000000:
            return data[: self.bsize]
        if self.lz4:
            return lz4_block(data, self.bsize)
        return zlib.decompressobj(-15).decompress(data)[: self.bsize]

    def read(self, lba, count=1):
        if not self.cso:
            self.f.seek(lba * 2048)
            return self.f.read(count * 2048)
        out = bytearray()
        start, end = lba * 2048, (lba + count) * 2048
        pos = start
        while pos < end:
            blk = pos // self.bsize
            data = self._block(blk)
            off = pos - blk * self.bsize
            take = min(end - pos, self.bsize - off)
            out += data[off:off + take]
            pos += take
        return bytes(out)

    def close(self):
        self.f.close()


def iso_dir_entries(sr, lba, size):
    data = sr.read(lba, (size + 2047) // 2048)
    i, out = 0, {}
    while i < len(data):
        ln = data[i]
        if ln == 0:
            i = (i // 2048 + 1) * 2048
            continue
        ext_lba, = struct.unpack_from("<I", data, i + 2)
        ext_size, = struct.unpack_from("<I", data, i + 10)
        flags = data[i + 25]
        nlen = data[i + 32]
        name = data[i + 33:i + 33 + nlen].decode("latin1").split(";")[0].upper()
        out[name] = (ext_lba, ext_size, bool(flags & 2))
        i += ln
    return out


def read_iso_identity(path):
    """-> (kind, sfo_dict, extra) kind is 'psp', 'ps1', 'pbp' or None"""
    try:
        with open(path, "rb") as f:
            if f.read(4) == bytes([0, 0x50, 0x42, 0x50]):       # a PS1 EBOOT.PBP renamed to .iso
                return "pbp", read_pbp_sfo(path), {}
        sr = SectorReader(path)
    except Exception:
        return None, {}, {}
    try:
        pvd = sr.read(16)
        if pvd[1:6] != b"CD001":
            return None, {}, {}
        root_lba, = struct.unpack_from("<I", pvd, 156 + 2)
        root_size, = struct.unpack_from("<I", pvd, 156 + 10)
        root = iso_dir_entries(sr, root_lba, root_size)
        if "PSP_GAME" in root:
            lba, size, _ = root["PSP_GAME"]
            pg = iso_dir_entries(sr, lba, size)
            extra = {}
            if "SYSDIR" in pg:
                sysd = iso_dir_entries(sr, *pg["SYSDIR"][:2])
                extra["patched"] = "EBOOT.OLD" in sysd
            if "PARAM.SFO" in pg:
                lba, size, _ = pg["PARAM.SFO"]
                return "psp", parse_sfo(sr.read(lba, (size + 2047) // 2048)[:size]), extra
            return "psp", {}, extra
        if "SYSTEM.CNF" in root:
            lba, size, _ = root["SYSTEM.CNF"]
            cnf = sr.read(lba)[:size].decode("latin1", "replace")
            m = re.search(r"cdrom0?:\\?([A-Z]{4}[_-]?\d{3}\.?\d{2})", cnf, re.I)
            serial = m.group(1).upper().replace("_", "").replace(".", "").replace("-", "") if m else ""
            return "ps1", {"DISC_ID": serial}, {}
        return None, {}, {}
    except Exception:
        return None, {}, {}
    finally:
        sr.close()


def read_pbp_sfo(path):
    try:
        with open(path, "rb") as f:
            head = f.read(40)
            if head[:4] != b"\0PBP":
                return {}
            offs = struct.unpack_from("<8I", head, 8)
            f.seek(offs[0])
            return parse_sfo(f.read(offs[1] - offs[0]))
    except Exception:
        return {}


def crc_file(path, skip=0):
    c = 0
    with open(path, "rb") as f:
        f.seek(skip)
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            c = zlib.crc32(b, c)
    return "%08X" % (c & 0xFFFFFFFF)


# --------------------------------------------------------------------------
# libretro databases (from tools/cache, or from the Setup app's snapshot)
# --------------------------------------------------------------------------

GAME_RE = re.compile(r'^game \($(.*?)^\)', re.M | re.S)
_SNAP = None


def use_snapshot(path):
    """read the databases and boxart lists from a snapshot instead of tools/cache"""
    global _SNAP
    with gzip.open(path, "rt", encoding="utf-8") as f:
        _SNAP = json.load(f)
    return _SNAP


def snapshot_date():
    return (_SNAP or {}).get("made", "")


def parse_dat(txt):
    games = []
    for m in GAME_RE.finditer(txt):
        body = m.group(1)
        nm = re.search(r'^\s*(?:name|comment) "(.*)"', body, re.M)
        if not nm:
            continue
        g = {"name": nm.group(1),
             "serials": set(s.upper().replace("-", "").replace("_", "").replace(".", "").replace(" ", "")
                            for s in re.findall(r'serial "([^"]+)"', body)),
             "crcs": set(c.upper() for c in re.findall(r'\bcrc ([0-9A-Fa-f]{8})', body))}
        y = re.search(r'releaseyear "(\d{4})"', body)
        g["year"] = y.group(1) if y else ""
        for fld in ("developer", "publisher"):
            v = re.search(fld + r' "([^"]*)"', body)
            g[fld] = v.group(1) if v else ""
        games.append(g)
    return games


def load_dat(name):
    """-> list of dicts: name, serials, crcs, year, developer, publisher"""
    if _SNAP is not None:
        return [{"name": e[0], "serials": set(e[1]), "crcs": set(e[2]), "year": e[3],
                 "developer": e[4], "publisher": e[5]} for e in _SNAP["dat"].get(name, [])]
    p = CACHE / "dat" / name
    if not p.exists():
        return []
    return parse_dat(p.read_text("utf-8", "replace"))


def load_list(listfile):
    if _SNAP is not None:
        return _SNAP["lists"].get(listfile, [])
    p = CACHE / "lists" / listfile
    lines = p.read_text("utf-8").splitlines() if p.exists() else []
    return [n[:-4] for n in lines if n.lower().endswith(".png")]


def make_snapshot(path):
    """packs tools/cache/dat and tools/cache/lists into one small file for the Setup app"""
    dat = {}
    for p in sorted((CACHE / "dat").glob("*.dat")):
        dat[p.name] = [[g["name"], sorted(g["serials"]), sorted(g["crcs"]), g["year"], g["developer"],
                        g["publisher"]] for g in parse_dat(p.read_text("utf-8", "replace"))]
    lists = {}
    for p in sorted((CACHE / "lists").glob("*.txt")):
        lists[p.name] = [n[:-4] for n in p.read_text("utf-8").splitlines() if n.lower().endswith(".png")]
    with gzip.open(path, "wt", encoding="utf-8", compresslevel=9) as f:
        json.dump({"version": 1, "made": time.strftime("%Y-%m-%d"), "dat": dat, "lists": lists}, f,
                  separators=(",", ":"))
    print(f"snapshot: {path} ({Path(path).stat().st_size / 1e6:.1f} MB)")


def by_name(games):
    return {g["name"]: g for g in games}


# --------------------------------------------------------------------------
# names
# --------------------------------------------------------------------------

def thumb_file(name):
    """libretro-thumbnails replaces &*/:`<>?\\|" with _"""
    return re.sub(r'[&*/:`<>?\\|"]', "_", name)


REGION_WORDS = {
    "usa": "USA", "u": "USA", "us": "USA", "europe": "Europe", "e": "Europe", "eu": "Europe",
    "japan": "Japan", "j": "Japan", "jp": "Japan", "asia": "Asia", "world": "World", "uk": "UK",
    "australia": "Australia", "korea": "Korea", "germany": "Germany", "france": "France",
}


def regions_of(name):
    out = set()
    for grp in re.findall(r"\(([^)]*)\)", name):
        for part in re.split(r"[,\s]+", grp.lower()):
            if part in REGION_WORDS:
                out.add(REGION_WORDS[part])
    return out


def strip_tags(s, release_no=True):
    s = re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", s)
    if release_no:
        s = re.sub(r"^\d{4}\s+-\s+", "", s)      # "0380 - " release numbers in file names
    s = re.sub(r"\s*#\s*\w+$", "", s)            # "Final Fantasy 5 Advance # GBA"
    return s.strip(" -_.")


def norm_title(s):
    s = strip_tags(s).lower()
    s = re.sub(r"^(.*), (the|a|an)\b", r"\2 \1", s)
    s = s.replace("&", " and ").replace("+", " and ")
    s = s.replace("é", "e").replace("è", "e").replace("ö", "o").replace("ü", "u")
    s = re.sub(r"\bdisney[- ]pixar\b|\bdisney's\b|\bdisney\b", " ", s)
    s = re.sub(r"[^a-z0-9]+", " ", s)
    s = re.sub(r"\b(the|a|an|of|and|in)\b", " ", s)
    return " ".join(s.split())


def key_of(s):
    """must match lib_key_of() in src/library.c: lowercase a-z0-9 only"""
    return "".join(ch for ch in s.lower() if ("a" <= ch <= "z") or ("0" <= ch <= "9"))


def sfo_title_clean(s):
    s = re.sub(r"\s+by\s+\S+.*$", "", s, flags=re.I)          # "... by luigi2498"
    s = re.sub(r"\s+v?\d+(\.\d+)+\w*\s*$", "", s)             # "... v0.8.2"
    s = re.sub(r"\s+PSP$", "", s)
    return s.strip()


def display_title(name, from_db=False):
    t = strip_tags(name, release_no=not from_db)
    t = re.sub(r"^(.*), (The|A|An)\b", r"\2 \1", t)
    t = t.replace(" - ", ": ", 1)
    return t


ROMAN = {"2": "ii", "3": "iii", "4": "iv", "5": "v", "6": "vi", "7": "vii", "8": "viii"}


def num_tokens(s):
    return set(t for t in s.split() if t.isdigit() or t in ROMAN.values())


# --------------------------------------------------------------------------
# images
# --------------------------------------------------------------------------

BAYER4 = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) + 0.5) / 16.0


def to_rgb565_dithered(img):
    a = np.asarray(img.convert("RGB"), dtype=np.float32)
    h, w, _ = a.shape
    th = np.tile(BAYER4, (h // 4 + 1, w // 4 + 1))[:h, :w]
    r = np.clip(np.floor(a[..., 0] / 255 * 31 + th), 0, 31).astype(np.uint16)
    g = np.clip(np.floor(a[..., 1] / 255 * 63 + th), 0, 63).astype(np.uint16)
    b = np.clip(np.floor(a[..., 2] / 255 * 31 + th), 0, 31).astype(np.uint16)
    return r | (g << 5) | (b << 11)          # GU_PSM_5650: red in the low bits


def pow2(n):
    p = 16
    while p < n:
        p *= 2
    return p


def fit_image(img, plat):
    (bw, bh), fixed = FIT[plat]
    img = img.convert("RGB")
    w, h = img.size
    if fixed:
        target = bw / bh
        aspect = w / h
        if abs(aspect / target - 1) > 0.16:          # very different shape: pad, don't distort
            if aspect > target:
                nh = round(w / target); canvas = Image.new("RGB", (w, nh), (12, 12, 14))
                canvas.paste(img, (0, (nh - h) // 2))
            else:
                nw = round(h * target); canvas = Image.new("RGB", (nw, h), (12, 12, 14))
                canvas.paste(img, ((nw - w) // 2, 0))
            img = canvas
        return img.resize((bw, bh), Image.LANCZOS)
    s = min(bw / w, bh / h)
    return img.resize((max(8, round(w * s)), max(8, round(h * s))), Image.LANCZOS)


def side_color(img):
    """colour for a cardboard box's sides: the cover's left edge, a bit darker"""
    a = np.asarray(img.convert("RGB"), dtype=np.float32)
    strip = a[:, : max(2, a.shape[1] // 14)].reshape(-1, 3)
    r, g, b = (strip.mean(0) * 0.8).astype(int)
    return 0xFF000000 | (int(b) << 16) | (int(g) << 8) | int(r)   # ABGR for the GU


CVR_DISC = 1          # flags: a 128x128 UMD disc label sits at (128, 0), beside the cover


def write_cvr(path, img, plat, disc=None):
    """CVR1: magic, u16 tex_w, tex_h, img_w, img_h, u32 side_abgr, u32 flags,
    then tex_w*tex_h u16 RGB565 pixels (rows beyond img are edge-padded).
    With a disc (PSP games), the texture is 256 wide and the disc label is at x 128."""
    fitted = fit_image(img, plat)
    iw, ih = fitted.size
    tw, th = pow2(iw), pow2(ih)
    canvas = Image.new("RGB", (tw, th))
    canvas.paste(fitted, (0, 0))
    if tw > iw:   # clamp-pad so filtering at the edge doesn't pull in black
        canvas.paste(fitted.crop((iw - 1, 0, iw, ih)).resize((tw - iw, ih)), (iw, 0))
    if th > ih:
        row = canvas.crop((0, ih - 1, tw, ih))
        canvas.paste(row.resize((tw, th - ih)), (0, ih))
    flags = 0
    if disc is not None and tw == 128:
        wide = Image.new("RGB", (256, th))
        wide.paste(canvas, (0, 0))
        wide.paste(disc.convert("RGB").resize((128, 128), Image.LANCZOS), (128, 0))
        canvas, tw, flags = wide, 256, CVR_DISC
    px = to_rgb565_dithered(canvas)
    with open(path, "wb") as f:
        f.write(b"CVR1" + struct.pack("<HHHHII", tw, th, iw, ih, side_color(fitted), flags))
        f.write(px.astype("<u2").tobytes())


def gen_disc(art, size=128):
    """a UMD label made from a game's XMB pictures: its background fills the disc, its icon
    printed on the ring below the white centre (the PSP draws the hub and shine)"""
    S = size * 2
    disc = vgrad(S, S, (24, 44, 96), (6, 10, 24))
    pic = (art or {}).get("PIC1.PNG") or (art or {}).get("PIC0.PNG")
    if pic:
        pw, ph = pic.size
        s = max(S / pw, S / ph)
        p = pic.convert("RGB").resize((int(pw * s + 1), int(ph * s + 1)), Image.LANCZOS)
        disc.paste(p.crop(((p.size[0] - S) // 2, (p.size[1] - S) // 2, (p.size[0] - S) // 2 + S,
                           (p.size[1] - S) // 2 + S)), (0, 0))
    icon = (art or {}).get("ICON0.PNG")
    if icon:
        iw = int(S * 0.50)
        ic = icon.resize((iw, max(1, int(icon.size[1] * iw / icon.size[0]))), Image.LANCZOS)
        x, y = (S - iw) // 2, int(S * 0.70)
        sh = Image.new("RGBA", (ic.size[0] + 16, ic.size[1] + 16), (0, 0, 0, 0))
        sh.paste((0, 0, 0, 150), (8, 8, 8 + ic.size[0], 8 + ic.size[1]))
        sh = sh.filter(ImageFilter.GaussianBlur(4))
        disc.paste(sh, (x - 6, y - 5), sh)
        disc.paste(ic, (x, y), ic)
    return disc.resize((size, size), Image.LANCZOS)


# --------------------------------------------------------------------------
# covers made from a game's own XMB pictures (no boxart, or no internet)
# --------------------------------------------------------------------------

FONTS = RES / "fonts"


def font(name, size):
    try:
        return ImageFont.truetype(str(FONTS / name), size)
    except OSError:
        return ImageFont.load_default()


def read_pbp_art(path):
    """ICON0, PIC0 and PIC1 from an EBOOT.PBP"""
    art = {}
    names = ["PARAM.SFO", "ICON0.PNG", "ICON1.PMF", "PIC0.PNG", "PIC1.PNG", "SND0.AT3", "DATA.PSP"]
    try:
        with open(path, "rb") as f:
            head = f.read(40)
            if head[:4] != bytes([0, 0x50, 0x42, 0x50]):
                return art
            offs = struct.unpack_from("<8I", head, 8)
            for i, nm in enumerate(names[:6]):
                if nm not in ("ICON0.PNG", "PIC0.PNG", "PIC1.PNG"):
                    continue
                size = offs[i + 1] - offs[i]
                if 0 < size < 4 << 20:
                    f.seek(offs[i])
                    try:
                        art[nm] = Image.open(io.BytesIO(f.read(size))).convert("RGBA")
                    except Exception:
                        pass
    except OSError:
        pass
    return art


def homebrew_title(folder_name, sfo_title):
    """the game's own title, tidied; or your folder name when the two have nothing in
    common (HALO 5's EBOOT calls itself "Dmr -n- Carbines")"""
    t = re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", sfo_title or "")
    t = re.sub(r"\s*-+\s*\(?PSP\)?\s*-*$", "", t, flags=re.I)
    t = re.sub(r"\s+v?\d+(\.\d+)+\w*\s*$", "", t).strip(" -_")
    words = lambda s: set(re.findall(r"[a-z0-9]+", s.lower()))
    if t and words(t) & words(folder_name):
        return t
    if t and (re.fullmatch(r"[A-Z]{4}\d{5}", folder_name) or len(key_of(folder_name)) <= 3):
        return t           # a folder called "NPUH10001" or "GAME" says nothing: use the title
    name = folder_name.replace("_", " ").strip()
    # "HALO 5" -> "Halo 5", but keep things like "II", "CSGO" as they are
    return " ".join(w.capitalize() if w.isupper() and len(w) > 3 and w.isalpha() and w not in ("CSGO",) else w
                    for w in name.split())


def read_iso_art(path):
    """ICON0.PNG and PIC1.PNG from inside a PSP ISO/CSO/ZSO."""
    art = {}
    try:
        sr = SectorReader(path)
        pvd = sr.read(16)
        root_lba, = struct.unpack_from("<I", pvd, 158)
        root_size, = struct.unpack_from("<I", pvd, 166)
        root = iso_dir_entries(sr, root_lba, root_size)
        pg = iso_dir_entries(sr, *root["PSP_GAME"][:2])
        for nm in ("ICON0.PNG", "PIC1.PNG", "PIC0.PNG"):
            if nm in pg:
                lba, size, _ = pg[nm]
                try:
                    art[nm] = Image.open(io.BytesIO(sr.read(lba, (size + 2047) // 2048)[:size])).convert("RGBA")
                except Exception:
                    pass
        sr.close()
    except Exception:
        pass
    return art


def wrap(draw, text, fnt, width):
    words = []
    for w in text.split():
        while draw.textlength(w, font=fnt) > width and len(w) > 4:
            cut = len(w)
            while cut > 1 and draw.textlength(w[:cut] + "-", font=fnt) > width:
                cut -= 1
            words.append(w[:cut] + "-")
            w = w[cut:]
        words.append(w)
    lines, cur = [], ""
    for w in words:
        test = (cur + " " + w).strip()
        if draw.textlength(test, font=fnt) <= width or not cur:
            cur = test
        else:
            lines.append(cur); cur = w
    if cur:
        lines.append(cur)
    return lines


def draw_title(img, box, title, size, color=(255, 255, 255), align="center", max_lines=4):
    d = ImageDraw.Draw(img)
    x0, y0, x1, y1 = box
    while size > 10:
        f = font("InterDisplay-Bold.otf", size)
        lines = wrap(d, title, f, x1 - x0)
        lh = int(size * 1.12)
        if len(lines) <= max_lines and lh * len(lines) <= y1 - y0:
            break
        size -= 2
    y = y0 + ((y1 - y0) - lh * len(lines)) // 2
    for ln in lines:
        w = d.textlength(ln, font=f)
        x = x0 + ((x1 - x0) - w) / 2 if align == "center" else x0
        d.text((x + 2, y + 2), ln, font=f, fill=(0, 0, 0, 160))
        d.text((x, y), ln, font=f, fill=color)
        y += lh


def vgrad(w, h, top, bottom):
    a = np.linspace(0, 1, h)[:, None, None]
    c = np.array(top)[None, None, :] * (1 - a) + np.array(bottom)[None, None, :] * a
    return Image.fromarray(np.repeat(c, w, axis=1).astype(np.uint8), "RGB")


def fill_with(bg, pic, box):
    """pic scaled to cover box (x0, y0, x1, y1) of bg, centred"""
    x0, y0, x1, y1 = box
    W, H = x1 - x0, y1 - y0
    pw, ph = pic.size
    s = max(W / pw, H / ph)
    p = pic.convert("RGB").resize((max(W, int(pw * s + 1)), max(H, int(ph * s + 1))), Image.LANCZOS)
    x, y = (p.size[0] - W) // 2, (p.size[1] - H) // 2
    bg.paste(p.crop((x, y, x + W, y + H)), (x0, y0))


def darken(bg, top, bottom, y0=0):
    """a black overlay from top% to bottom% opacity, down the picture"""
    W, H = bg.size
    shade = Image.new("RGB", (W, H), (0, 0, 0))
    ramp = np.zeros((H, 1))
    ramp[y0:, 0] = np.linspace(top, bottom, H - y0)
    mask = Image.fromarray((ramp * np.ones((1, W))).astype(np.uint8), "L")
    return Image.composite(shade, bg, mask)


def paste_shadowed(bg, img, x, y, blur=10, alpha=170):
    sh = Image.new("RGBA", (img.size[0] + blur * 4, img.size[1] + blur * 4), (0, 0, 0, 0))
    sh.paste((0, 0, 0, alpha), (blur * 2, blur * 2, blur * 2 + img.size[0], blur * 2 + img.size[1]))
    sh = sh.filter(ImageFilter.GaussianBlur(blur))
    bg.paste(sh, (x - blur * 2 + blur // 2 + 2, y - blur * 2 + blur // 2 + 4), sh)
    bg.paste(img, (x, y), img if img.mode == "RGBA" else None)


def gen_cover(g, art=None):
    plat, title = g["plat"], g["title"]
    art = art or {}
    if plat == "psp":
        W, H = 360, 620
        band = 58
        bg = vgrad(W, H, (18, 32, 70), (4, 6, 14))
        pic = art.get("PIC1.PNG") or art.get("PIC0.PNG")
        if pic:
            pw, ph = pic.size
            s = (H - band) / ph
            pic = pic.resize((max(W, int(pw * s)), H - band), Image.LANCZOS)
            x = (pic.size[0] - W) // 2
            bg.paste(pic.crop((x, 0, x + W, H - band)).convert("RGB"), (0, band))
        bg = darken(bg, 40, 200)
        d = ImageDraw.Draw(bg)
        d.rectangle((0, 0, W, band), fill=(8, 8, 10))
        d.text((18, 9), "PSP", font=font("InterDisplay-ExtraBold.otf", 36), fill=(245, 245, 245))
        icon = art.get("ICON0.PNG")
        if icon:
            iw = W - 60
            icon = icon.resize((iw, int(icon.size[1] * iw / icon.size[0])), Image.LANCZOS)
            paste_shadowed(bg, icon, 30, 150)
            draw_title(bg, (24, 380, W - 24, H - 30), title, 40)
        else:
            draw_title(bg, (24, 160, W - 24, H - 60), title, 46)
        return bg
    if plat == "ps1":
        # a jewel-case insert: the game's XMB background, its icon (on PS1 EBOOTs this is
        # usually the front cover), the black PlayStation spine and the title
        W = H = 512
        spine = 62
        bg = vgrad(W, H, (40, 40, 52), (8, 8, 12))
        pic = art.get("PIC1.PNG") or art.get("PIC0.PNG")
        if pic:
            fill_with(bg, pic, (spine, 0, W, H))
            bg = darken(bg, 70, 190)
        d = ImageDraw.Draw(bg)
        d.rectangle((0, 0, spine, H), fill=(6, 6, 8))
        strip = Image.new("RGB", (H, spine), (6, 6, 8))
        ImageDraw.Draw(strip).text((150, 12), "PlayStation", font=font("InterDisplay-Bold.otf", 30), fill=(235, 235, 235))
        bg.paste(strip.rotate(90, expand=True), (0, 0))
        icon = art.get("ICON0.PNG")
        if icon:
            iw = 300
            ih = int(icon.size[1] * iw / icon.size[0])
            if ih > 300:
                ih, iw = 300, int(icon.size[0] * 300 / icon.size[1])
            ic = icon.resize((iw, ih), Image.LANCZOS)
            paste_shadowed(bg, ic, spine + (W - spine - iw) // 2, 36 + (300 - ih) // 2)
            draw_title(bg, (spine + 24, 356, W - 24, H - 18), title, 44, max_lines=3)
        else:
            draw_title(bg, (spine + 28, 60, W - 30, H - 60), title, 58)
        return bg
    if plat in ("gba", "gb", "gbc"):
        W, H = 480, 500
        band_txt = {"gba": "GAME BOY ADVANCE", "gb": "GAME BOY", "gbc": "GAME BOY COLOR"}[plat]
        band_col = {"gba": (52, 38, 120), "gb": (40, 40, 40), "gbc": (120, 30, 90)}[plat]
        bg = vgrad(W, H, (235, 235, 240), (190, 192, 205))
        d = ImageDraw.Draw(bg)
        d.rectangle((0, 0, W, 64), fill=band_col)
        d.text((22, 14), band_txt, font=font("InterDisplay-ExtraBold.otf", 32), fill=(255, 255, 255))
        art_box = Image.new("RGB", (W - 60, H - 150), (0, 0, 0))
        art_box.paste(vgrad(W - 60, H - 150, tuple(min(255, c + 60) for c in band_col), (10, 10, 20)))
        bg.paste(art_box, (30, 90))
        draw_title(bg, (50, 100, W - 50, H - 70), title, 46)
        return bg
    # nes: the black-box look
    W, H = 360, 500
    bg = Image.new("RGB", (W, H), (8, 8, 8))
    d = ImageDraw.Draw(bg)
    for i in range(0, W + H, 22):
        d.line((0, H - 120 + i * 0.0, i, H), fill=(70, 70, 70), width=1)
    for y in range(H - 140, H, 14):
        d.line((0, y, W, y), fill=(55, 55, 55))
    for x in range(0, W, 14):
        d.line((x, H - 140, x, H), fill=(55, 55, 55))
    d.rectangle((0, 0, W, 8), fill=(200, 20, 30))
    draw_title(bg, (24, 40, W - 24, H - 170), title, 44, align="left")
    d.text((24, H - 36), "NES", font=font("InterDisplay-ExtraBold.otf", 22), fill=(220, 220, 220))
    return bg


# --------------------------------------------------------------------------
# scanning game folders on a PC (--sources, --add)
# --------------------------------------------------------------------------

def iso_game(p, log=None):
    kind, sfo, extra = read_iso_identity(p)
    serial = (sfo.get("DISC_ID") or "").upper()
    g = {"plat": "psp", "file": p.name, "path": str(p), "key": key_of(p.stem), "serial": serial,
         "sfo_title": sfo.get("TITLE", ""), "size": p.stat().st_size}
    if kind == "ps1":
        g["note"] = "a PS1 disc image in the ISO folder: the PSP can't start it (convert it to an EBOOT with pop-fe)"
    elif kind == "pbp":
        g["plat"] = "ps1"; g["iso_pbp"] = True
        g["note"] = "PS1 EBOOT renamed to .iso"
    elif kind is None:
        g["note"] = "couldn't read the disc ID inside (damaged, or a format I can't open)"
    return g


def rom_game(p, rp):
    g = {"plat": rp, "file": p.name, "path": str(p), "key": key_of(p.stem), "serial": "",
         "size": p.stat().st_size, "crc": crc_file(p)}
    if rp == "nes" and p.stat().st_size > 16:
        g["crc2"] = crc_file(p, 16)
    if rp == "gba":
        with open(p, "rb") as f:
            f.seek(0xAC); code = f.read(4)
        if code.isalnum():
            g["serial"] = code.decode()
    return g


def scan(sources, log):
    games = []
    for plat, folder in sources:
        folder = Path(folder)
        if not folder.exists():
            log(f"! missing folder {folder}")
            continue
        if plat == "psp":
            for p in sorted(folder.iterdir()):
                if p.suffix.lower() in ISO_EXT:
                    games.append(iso_game(p))
        elif plat == "ps1":
            for d in sorted(folder.iterdir()):
                eb = d / "EBOOT.PBP"
                if not d.is_dir() or not eb.exists():
                    continue
                sfo = read_pbp_sfo(eb)
                cat = sfo.get("CATEGORY", "")
                if cat and cat != "ME":       # homebrew (e.g. an emulator), not a PS1 game
                    log(f"  skip {d.name}: EBOOT category {cat}")
                    continue
                games.append({"plat": "ps1", "file": d.name, "key": key_of(d.name), "path": str(eb),
                              "serial": (sfo.get("DISC_ID") or "").upper(),
                              "sfo_title": sfo.get("TITLE", ""), "size": eb.stat().st_size})
        elif plat == "hb":
            # homebrew games: the EBOOT at the top of each folder (ones deeper down,
            # like CSGO Port/cstrike or HALO 5/ID1, are game data, not games)
            for d in sorted(folder.iterdir()):
                eb = d / "EBOOT.PBP"
                if not d.is_dir() or not eb.exists():
                    continue
                sfo = read_pbp_sfo(eb)
                if sfo.get("CATEGORY") == "ME":
                    continue
                games.append({"plat": "hb", "file": d.name, "key": key_of(d.name), "serial": "",
                              "sfo_title": sfo.get("TITLE", ""), "size": eb.stat().st_size, "path": str(eb)})
        else:
            for p in sorted(folder.iterdir()):
                rp = ROM_EXT.get(p.suffix.lower())
                if rp:
                    games.append(rom_game(p, rp))
    return games


# --------------------------------------------------------------------------
# scanning a memory stick, the same way the PSP app does (src/library.c)
# --------------------------------------------------------------------------

def _dirs(p):
    try:
        return sorted((d for d in p.iterdir() if d.is_dir()), key=lambda d: d.name.lower())
    except OSError:
        return []


def emulator_kind(folder):
    """the emulators the PSP app knows (detect_emu in src/library.c)"""
    if (folder / "gba_bios.bin").exists() or (folder / "game_config.txt").exists():
        return "gpSP (Game Boy Advance)"
    if (folder / "famicom.dat").exists():
        return "NesterJ (NES)"
    if (folder / "retroarch.cfg").exists() or (folder / "cores").is_dir():
        return "RetroArch"
    return None


def roms_below(folder, depth=3):
    """ROM files in a folder and its subfolders (as deep as the PSP app looks)"""
    out = []
    try:
        for p in folder.iterdir():
            if p.is_dir():
                if depth > 0:
                    out += roms_below(p, depth - 1)
            elif p.suffix.lower() in ROM_EXT:
                out.append(p)
    except OSError:
        pass
    return out


def not_a_game(name, title):
    return (name.upper() == "UPDATE" or name.startswith("%") or name.startswith("__SCE__")
            or "Update ver" in (title or ""))


def scan_device(root, log, progress=None):
    """-> (games, info). root is a memory stick (E:\\) or anything laid out like one."""
    root = Path(root)
    games, seen = [], set()
    info = {"emulators": [], "rom_homebrew": [], "skipped": [], "iso_dir": False, "game_dir": False,
            "rom_dirs": [], "ark": False}

    def tick(what):
        if progress:
            progress("scan", len(games), 0, what)

    # ISO/ and one level of subfolders (not ISO/VIDEO)
    iso = root / "ISO"
    if iso.is_dir():
        info["iso_dir"] = True
        stack = [(iso, 1)]
        while stack:
            d, depth = stack.pop(0)
            try:
                entries = sorted(d.iterdir(), key=lambda p: p.name.lower())
            except OSError:
                continue
            for p in entries:
                if p.is_dir():
                    if depth > 0 and p.name.upper() != "VIDEO":
                        stack.append((p, depth - 1))
                elif p.suffix.lower() in ISO_EXT:
                    g = iso_game(p)
                    g["where"] = "ISO"
                    games.append(g)
                    tick(p.name)

    # PSP/GAME: PS1 games, PSN games, homebrew (CAT_ folders one level down)
    gd = root / "PSP" / "GAME"
    app_folders = []
    if gd.is_dir():
        info["game_dir"] = True
        stack = [(gd, 1)]
        while stack:
            d, depth = stack.pop(0)
            for f in _dirs(d):
                eb = f / "EBOOT.PBP"
                if not eb.exists():
                    if depth > 0 and f.name.upper().startswith("CAT_"):
                        stack.append((f, depth - 1))
                    continue
                sfo = read_pbp_sfo(eb)
                cat, title = sfo.get("CATEGORY", ""), sfo.get("TITLE", "")
                if f.name.lower() == "coverflowpsp" or title == "Cover Flow PSP":
                    app_folders.append(f)
                    continue
                size = eb.stat().st_size
                if cat == "ME":
                    games.append({"plat": "ps1", "file": f.name, "key": key_of(f.name), "path": str(eb),
                                  "serial": (sfo.get("DISC_ID") or "").upper(), "sfo_title": title,
                                  "size": size, "where": "PSP/GAME"})
                    tick(f.name)
                    continue
                emu = emulator_kind(f)
                if emu:
                    info["emulators"].append((f.name, emu))
                    continue
                if not_a_game(f.name, title):
                    info["skipped"].append(f.name)
                    continue
                if roms_below(f):
                    # ROMs inside a homebrew: it's their emulator, not a game (the PSP app
                    # opens them with it)
                    info["rom_homebrew"].append(f.name)
                    continue
                if cat == "EG":
                    games.append({"plat": "psp", "psn": True, "file": f.name, "key": key_of(f.name),
                                  "path": str(eb), "serial": (sfo.get("DISC_ID") or "").upper(),
                                  "sfo_title": title, "size": size, "where": "PSP/GAME"})
                else:
                    games.append({"plat": "hb", "file": f.name, "key": key_of(f.name), "path": str(eb),
                                  "serial": "", "sfo_title": title, "size": size, "where": "PSP/GAME"})
                tick(f.name)

    # ROMs: inside any PSP/GAME folder (3 deep) and in ROMS, ROM, GBA, GB, GBC, NES (2 deep)
    rom_files = []
    for f in _dirs(gd) if gd.is_dir() else []:
        rom_files += roms_below(f, 3)
    for name in ("ROMS", "ROM", "GBA", "GB", "GBC", "NES"):
        d = root / name
        if d.is_dir():
            info["rom_dirs"].append(name)
            rom_files += roms_below(d, 2)
    for p in rom_files:
        k = str(p).lower()
        if k in seen:
            continue
        seen.add(k)
        try:
            games.append(rom_game(p, ROM_EXT[p.suffix.lower()]))
            games[-1]["where"] = str(p.parent.relative_to(root))
            tick(p.name)
        except OSError:
            info["skipped"].append(p.name)
    info["ark"] = (root / "PSP" / "SAVEDATA" / "ARK_01234").is_dir() or (root / "SEPLUGINS").is_dir()
    info["app_folders"] = [str(a) for a in app_folders]
    return games, info


# --------------------------------------------------------------------------
# the databases and boxart lists, loaded once
# --------------------------------------------------------------------------

RF = "https://raw.githubusercontent.com/jimbob4000/hexflow-covers/main/Covers/"
LR = "https://raw.githubusercontent.com/libretro-thumbnails/{}/master/Named_Boxarts/"

# cover sources, best first. RetroFlow's set (jimbob4000/hexflow-covers) is what RetroFlow on
# the Vita downloads: PSP covers by title ID, PS1 / retro covers by name. libretro-thumbnails
# is the other big set, by No-Intro / Redump name.
SOURCE_DEFS = {
    "psp": [("rf", "id", RF + "PSP/", "hex_PSP.txt"),
            ("lr", "name", LR.format(THUMB_REPO["psp"]), "psp.txt")],
    "ps1": [("rf", "name", RF + "PS1/", "hex_PS1.txt"),
            ("lr", "name", LR.format(THUMB_REPO["ps1"]), "ps1.txt")],
    "gba": [("lr", "name", LR.format(THUMB_REPO["gba"]), "gba.txt"),
            ("rf", "name", RF + "Retro/GBA/Covers/", "hexretro_GBA.txt")],
    "gb":  [("lr", "name", LR.format(THUMB_REPO["gb"]), "gb.txt"),
            ("rf", "name", RF + "Retro/GB/Covers/", "hexretro_GB.txt")],
    "gbc": [("lr", "name", LR.format(THUMB_REPO["gbc"]), "gbc.txt"),
            ("rf", "name", RF + "Retro/GBC/Covers/", "hexretro_GBC.txt")],
    "nes": [("lr", "name", LR.format(THUMB_REPO["nes"]), "nes.txt"),
            ("rf", "name", RF + "Retro/NES/Covers/", "hexretro_NES.txt")],
}
SIBLINGS = {"gb": ["gbc", "gba"], "gbc": ["gb", "gba"], "gba": ["gb", "gbc"]}


class Source:
    def __init__(self, plat, sid, kind, url, listfile):
        self.plat, self.sid, self.kind, self.url = plat, sid, kind, url
        self.names = load_list(listfile)
        self.set = set(self.names)
        self.norm = [norm_title(n) for n in self.names] if kind == "name" else None

    def find(self, name):
        for c in (name, thumb_file(name)):
            if c in self.set:
                return c
        return None

    def tag(self):
        return f"{self.sid}_{self.plat}"


class RefData:
    """the game databases (serials, CRCs, years) and the boxart lists"""

    def __init__(self):
        self.dats = {
            "psp": load_dat("psp_redump.dat"), "ps1": load_dat("ps1_redump.dat"),
            "gba": load_dat("gba_nointro.dat"), "gb": load_dat("gb_nointro.dat"),
            "gbc": load_dat("gbc_nointro.dat"), "nes": load_dat("nes_nointro.dat"),
        }
        self.years = {"psp": by_name(load_dat("psp_year.dat")), "gba": by_name(load_dat("gba_year.dat")),
                      "gb": by_name(load_dat("gb_year.dat")), "gbc": by_name(load_dat("gbc_year.dat")),
                      "nes": by_name(load_dat("nes_year.dat"))}
        self.ps1meta_serial = {}
        for g in load_dat("ps1_meta.dat"):
            for s in g["serials"]:
                self.ps1meta_serial.setdefault(s, g)
        self.serial_idx, self.crc_idx, self.base_idx = {}, {}, {}
        for plat, lst in self.dats.items():
            for g in lst:
                for s in g["serials"]:
                    self.serial_idx.setdefault((plat, s), []).append(g["name"])
                for c in g["crcs"]:
                    self.crc_idx.setdefault((plat, c), []).append(g["name"])
                self.base_idx.setdefault((plat, norm_title(g["name"])), []).append(g)
        self.year_keys = {}
        for yp, ylist in self.years.items():
            for yg in ylist.values():
                if yg["year"]:
                    for k in yg["serials"] | yg["crcs"]:
                        self.year_keys.setdefault((yp, k), yg["year"])
        self.srcs = {p: [Source(p, *d) for d in defs] for p, defs in SOURCE_DEFS.items()}

    def known_serial(self, plat, serial):
        return bool(serial) and (plat, serial.replace("-", "")) in self.serial_idx


def token_sorted(s):
    return " ".join(sorted(s.split()))


def fuzzy(query, src, want):
    q = norm_title(query)
    if not q:
        return None, 0.0
    qs = token_sorted(q)
    qtoks = set(q.split())
    qnums = set(ROMAN.get(t, t) for t in num_tokens(q))
    best, best_score = None, 0.0
    for cand, cn in zip(src.names, src.norm):
        if not cn or not (set(cn.split()) & qtoks):
            continue
        r = max(difflib.SequenceMatcher(None, q, cn).ratio(),
                difflib.SequenceMatcher(None, qs, token_sorted(cn)).ratio())
        if r < 0.6:
            continue
        cnums = set(ROMAN.get(t, t) for t in num_tokens(cn))
        if qnums != cnums:                       # never cross sequels (FIFA 12 vs 13)
            r -= 0.3
        cregs = regions_of(cand)
        if want and cregs & want:
            r += 0.04
        elif want and cregs:
            r -= 0.01
        if re.search(r"\((Beta|Proto|Demo|Sample|Kiosk)", cand):
            r -= 0.05
        if r > best_score:
            best, best_score = cand, r
    return best, best_score


def region_rank(name, want):
    regs = regions_of(name)
    if want and regs & want:
        return 0
    if "USA" in regs or "World" in regs:
        return 1
    if "Europe" in regs:
        return 2
    return 3


# --------------------------------------------------------------------------
# matching every game to a boxart (and a proper title / year)
# --------------------------------------------------------------------------

def mark_duplicates(games):
    """renamed PS1 EBOOTs that are also in the PS1 folder: list once"""
    folder_serials = {g["serial"] for g in games if g["plat"] == "ps1" and not g.get("iso_pbp")}
    for g in games:
        if g.get("iso_pbp") and g.get("serial") in folder_serials:
            g["plat"] = "dup"


def match_games(games, ref, progress=None):
    srcs = ref.srcs
    for n, g in enumerate(games):
        if progress and n % 8 == 0:
            progress("match", n, len(games), g["file"])
        plat = g["plat"]
        if plat == "dup":
            g["title"] = display_title(Path(g["file"]).stem)
            continue
        if plat == "hb":                 # fan-made: no boxart anywhere; made from its own art
            g["title"] = homebrew_title(g["file"], g.get("sfo_title"))
            continue
        want = regions_of(g["file"])
        db = []
        if g.get("serial"):
            db += ref.serial_idx.get((plat, g["serial"].replace("-", "")), [])
        for c in (g.get("crc"), g.get("crc2")):
            if c:
                db += ref.crc_idx.get((plat, c), [])
                for sib in SIBLINGS.get(plat, []):
                    db += ref.crc_idx.get((sib, c), [])
        db = sorted(set(db), key=lambda n: (region_rank(n, want), len(n)))
        if db:
            g["dbname"] = db[0]

        pick = None                                  # (source, file name, how)
        # 1. by title ID (RetroFlow PSP covers)
        if g.get("serial"):
            for s in srcs[plat]:
                if s.kind == "id" and s.find(g["serial"]):
                    pick = (s, g["serial"], "title ID")
                    break
        # 2. exact database name
        if not pick:
            for nm in db:
                for s in srcs[plat] + [x for sib in SIBLINGS.get(plat, []) for x in srcs[sib]]:
                    if s.kind == "name" and s.find(nm):
                        pick = (s, s.find(nm), "database name")
                        break
                if pick:
                    break
        # 3. same game, another region / revision
        if not pick and db:
            others = sorted(ref.base_idx.get((plat, norm_title(db[0])), []),
                            key=lambda x: region_rank(x["name"], want))
            for o in others:
                for s in srcs[plat]:
                    if s.kind == "id":
                        for ser in sorted(o["serials"]):
                            if s.find(ser):
                                pick = (s, ser, "same game, other region")
                                break
                    elif s.find(o["name"]):
                        pick = (s, s.find(o["name"]), "same game, other region")
                    if pick:
                        break
                if pick:
                    break
        # 4. fuzzy name (strict)
        if not pick:
            own_name = g["file"] if plat == "ps1" else Path(g["file"]).stem
            if g.get("psn"):
                own_name = ""                        # "NPUH10001" is no name
            queries = [q for q in (g.get("dbname"), own_name, g.get("sfo_title")) if q]
            best = (None, None, 0.0)
            pool = srcs[plat] + [x for sib in SIBLINGS.get(plat, []) for x in srcs[sib]]
            for s in pool:
                if s.kind != "name":
                    continue
                pen = 0.0 if s.plat == plat else 0.03
                for q in queries:
                    b, sc = fuzzy(q, s, want)
                    if b and sc - pen > best[2]:
                        best = (s, b, sc - pen)
            if best[0] and best[2] >= 0.86:
                pick = (best[0], best[1], f"name {best[2]:.2f}")
                g.setdefault("dbname", best[1])
            elif best[0]:
                g["near"] = f"{best[1]} ({best[2]:.2f})"
        if pick:
            g["src"], g["thumb"], g["how"] = pick

        # ---- title / year
        own = g["file"] if (plat == "ps1" and "." not in g["file"][-4:]) else Path(g["file"]).stem
        if g.get("psn") and g.get("sfo_title"):
            own = sfo_title_clean(g["sfo_title"])
        elif not g.get("dbname") and g.get("sfo_title") and (
                len(strip_tags(own)) <= 4 or (plat == "psp" and " " not in own)):
            own = sfo_title_clean(g["sfo_title"])   # folders called "FF", homebrew "tboirpsp0301"
        name_for_title = g.get("dbname") if g.get("dbname") and "(" in g["dbname"] else None
        g["title"] = display_title(name_for_title, True) if name_for_title else display_title(own)
        if plat == "ps1" and g.get("serial") in ref.ps1meta_serial:
            m = ref.ps1meta_serial[g["serial"]]
            g["year"], g["dev"], g["pub"] = m["year"], m["developer"], m["publisher"]
        ym = ref.years.get(plat, {}).get(g.get("dbname", ""))
        if ym and ym["year"]:
            g["year"] = ym["year"]
        if not g.get("year"):
            for k in (g.get("serial", "").replace("-", ""), g.get("crc"), g.get("crc2")):
                if k and (plat, k) in ref.year_keys:
                    g["year"] = ref.year_keys[(plat, k)]
                    break


def titles_only(games):
    """no databases: titles from the file / folder / the game's own PARAM.SFO"""
    for g in games:
        if g["plat"] == "hb":
            g["title"] = homebrew_title(g["file"], g.get("sfo_title"))
            continue
        own = g["file"] if (g["plat"] == "ps1" and "." not in g["file"][-4:]) else Path(g["file"]).stem
        if g.get("sfo_title") and (g.get("psn") or len(strip_tags(own)) <= 4 or
                                   (g["plat"] in ("psp", "ps1") and " " not in own)):
            own = sfo_title_clean(g["sfo_title"])
        g["title"] = display_title(own)


# --------------------------------------------------------------------------
# downloading
# --------------------------------------------------------------------------

UA = "CoverFlowPSP-Setup/1.0"


def http_get(url, tries=3, timeout=30):
    for i in range(tries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA})
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
            time.sleep(1 + i)
        except Exception:
            time.sleep(1 + i)
    return None


def online():
    """can we reach the cover servers? (both live on raw.githubusercontent.com)"""
    for url in (RF + "PSP/ULUS10041.png", "https://raw.githubusercontent.com/libretro-thumbnails/"
                "Sony_-_PlayStation_Portable/master/README.md"):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA}, method="HEAD")
            with urllib.request.urlopen(req, timeout=8):
                return True
        except urllib.error.HTTPError as e:
            if e.code in (404, 405):
                return True                      # the server answered: we're online
        except Exception:
            continue
    return False


def fetch_covers(games, thumbs, progress=None, workers=8, offline=False):
    """downloads every matched boxart into thumbs/ (kept, so running again is quick).
    offline: only the ones downloaded on an earlier run."""
    thumbs = Path(thumbs)

    def fetch(g):
        s = g["src"]
        dest = thumbs / s.tag() / (thumb_file(g["thumb"]) + ".png")
        if dest.exists() and dest.read_bytes()[:2] in (bytes([0x89, 0x50]), bytes([0xFF, 0xD8])):
            return g, dest
        if offline:
            return g, None
        dest.parent.mkdir(parents=True, exist_ok=True)
        url = s.url + urllib.parse.quote(g["thumb"] + ".png")
        data = http_get(url)
        for _ in range(3):        # libretro-thumbnails uses git symlinks: the file holds the target path
            if not data or data[:4] == b"\x89PNG" or data[:2] == b"\xff\xd8" or len(data) > 1024:
                break
            url = urllib.parse.urljoin(url, urllib.parse.quote(data.decode("utf-8", "replace").strip()))
            data = http_get(url)
        if not data or not (data[:4] == b"\x89PNG" or data[:2] == b"\xff\xd8"):
            return g, None
        dest.write_bytes(data)
        return g, dest

    todo = [g for g in games if g.get("thumb")]
    results = []
    with cf.ThreadPoolExecutor(workers) as ex:
        for i, r in enumerate(ex.map(fetch, todo)):
            results.append(r)
            if progress:
                progress("download", i + 1, len(todo), r[0]["title"])
    for g, path in results:
        if path:
            g["boxart"] = path
        elif not offline:
            g["near"] = "download failed"
    return results


# --------------------------------------------------------------------------
# writing the cover pack
# --------------------------------------------------------------------------

def game_art(g):
    """the game's own XMB pictures (ICON0 / PIC1), if it has any"""
    if g.get("path") and g["plat"] in ("psp", "hb", "ps1"):
        p = Path(g["path"])
        if p.suffix.lower() in ISO_EXT and not g.get("iso_pbp"):
            return read_iso_art(p)
        return read_pbp_art(p)
    return {}


def cover_id(g):
    return "%08x" % (zlib.crc32(f"{g['plat']}|{g['key']}".encode()) & 0xFFFFFFFF)


def write_pack(games, out, progress=None, ref=None, keep_png=None):
    """covers into out/covers/<platform>/, and out/games.idx. Every PSP game gets a UMD disc
    label made from its XMB pictures beside its cover (so it can be shown as a UMD); games
    with no boxart get a whole cover made from those pictures ("x": shown as UMDs)."""
    out = Path(out)
    for sub in ("psp", "ps1", "gba", "gb", "gbc", "nes"):
        (out / "covers" / sub).mkdir(parents=True, exist_ok=True)
        for old in (out / "covers" / sub).glob("*.cvr"):    # (covers/default and covers/auto are kept)
            old.unlink()
    # plain cases for games added after this pack was built
    (out / "covers" / "default").mkdir(parents=True, exist_ok=True)
    for sub in ("psp", "ps1", "gba", "gb", "gbc", "nes"):
        if not (out / "covers" / "default" / f"{sub}.cvr").exists():
            write_cvr(out / "covers" / "default" / f"{sub}.cvr", gen_cover({"plat": sub, "title": " "}), sub)

    todo = [g for g in games if g["plat"] != "dup"]
    for n, g in enumerate(todo):
        if progress:
            progress("covers", n, len(todo), g["title"])
        sub = "psp" if g["plat"] == "hb" else g["plat"]
        art = game_art(g) if sub in ("psp", "ps1") else {}
        disc = gen_disc(art) if sub == "psp" and art else None
        cid = cover_id(g)
        img = None
        if g.get("boxart"):
            try:
                img = Image.open(g["boxart"])
                img.load()
            except Exception as e:
                g["near"] = f"bad image ({e})"
                img = None
        if img is not None:
            write_cvr(out / "covers" / sub / f"{cid}.cvr", img, sub, disc)
            g["cover"] = f"{sub}/{cid}.cvr"
            continue
        # no boxart: a cover from the game's own pictures
        g.pop("how", None)
        img = gen_cover(dict(g, plat=sub), art)
        if sub == "psp" and disc is None:
            disc = gen_disc(art)
        # a PSP ISO with its own art but in no game database is a homebrew port
        # (Cuphead, Plants vs Zombies, The Binding of Isaac): it counts as homebrew
        if (g["plat"] == "psp" and not g.get("psn") and art.get("ICON0.PNG") and
                not (ref and ref.known_serial("psp", g.get("serial", ""))) and not g.get("dbname")):
            g["homebrew"] = True
        if g["plat"] == "hb":
            g["homebrew"] = True
        write_cvr(out / "covers" / sub / f"{cid}.cvr", img, sub, disc)
        g["cover"], g["xmb"] = f"{sub}/{cid}.cvr", True
        g["how"] = "made from its XMB pictures" if art else "made from its name"
        if keep_png is not None:
            img.save(Path(keep_png) / f"generated_{g['plat']}_{cid}.png")
            if disc is not None:
                disc.save(Path(keep_png) / f"disc_{cid}.png")
    if progress:
        progress("covers", len(todo), len(todo), "")
    write_index(games, out / "games.idx")


def write_index(games, path):
    def clean(s):
        s = (s or "").replace("\t", " ").replace("\n", " ")
        return s.encode("cp1252", "replace").decode("cp1252")

    with open(path, "w", encoding="cp1252", newline="\n") as f:
        f.write("CFIDX1\n")
        f.write("# platform\tkey\tserial\tcover\tyear\ttitle\tdeveloper\tpublisher\t"
                "flags (h: homebrew, x: cover made from its XMB pictures, n: PSN game)\n")
        for g in games:
            plat = "hb" if g.get("psn") else g["plat"]
            keys = [g["key"]]
            if plat == "hb" and key_of(g.get("sfo_title", "")) not in ("", g["key"]):
                keys.append(key_of(g["sfo_title"]))    # found even if its folder is renamed
            flags = ("h" if g.get("homebrew") else "") + ("x" if g.get("xmb") else "") + ("n" if g.get("psn") else "")
            for k in keys:
                f.write("\t".join(clean(x) for x in (
                    plat, k, g.get("serial", "").replace("-", ""), g.get("cover", "-"),
                    g.get("year", ""), g["title"], g.get("dev", ""), g.get("pub", ""), flags)) + "\n")


def summary(games, log):
    by = {}
    for g in games:
        by.setdefault(g["plat"], []).append(g)
    for plat, lst in by.items():
        ok = sum(1 for g in lst if g.get("cover") and not g.get("xmb"))
        log(f"{plat.upper():4} {ok}/{len(lst)} boxarts")
    hows = {}
    for g in games:
        if g.get("cover"):
            k = g.get("how") or "?"
            k = "name (fuzzy)" if str(k).startswith("name") else k
            hows[k] = hows.get(k, 0) + 1
    log("  covers: " + ", ".join(f"{k} {v}" for k, v in hows.items()))
    log("\nMatched by name only (check these look right):")
    for g in games:
        if g.get("cover") and not g.get("xmb") and str(g.get("how")).startswith("name"):
            log(f"  [{g['plat']}] {g['file']}  ->  {g['thumb']}  ({g['how']})")
    log("\nNo boxart anywhere, cover made from the game itself:")
    for g in games:
        if g.get("xmb"):
            log(f"  [{g['plat']}] {g['file']}  ({g['how']}{'; nearest: ' + g['near'] if g.get('near') else ''})")
    log("\nHidden (duplicates of games already in the PS1 folder):")
    for g in games:
        if g["plat"] == "dup":
            log(f"  {g['file']}")
    log("\nNotes:")
    for g in games:
        if g.get("note"):
            log(f"  [{g['plat']}] {g['file']}: {g['note']}")


# --------------------------------------------------------------------------
# the whole job, and the command line
# --------------------------------------------------------------------------

def read_sources(path):
    """a text file of "platform  folder" lines (# starts a comment)"""
    out = []
    for line in Path(path).read_text("utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        if len(parts) == 2:
            out.append((parts[0].lower(), parts[1].strip().strip('"')))
    return out


def build(games, out, thumbs, report_path=None, offline=False, keep_png=None, log=print):
    """matches, downloads and writes the pack for games already scanned; returns the report"""
    t0 = time.time()
    report = []

    def say(s):
        log(s)
        report.append(s)

    say(f"{len(games)} games")
    mark_duplicates(games)
    ref = RefData()
    match_games(games, ref)
    if not offline:
        say(f"Downloading {sum(1 for g in games if g.get('thumb'))} covers (saved ones are skipped)...")
    fetch_covers(games, thumbs, offline=offline)
    if keep_png:
        Path(keep_png).mkdir(parents=True, exist_ok=True)
    write_pack(games, out, ref=ref, keep_png=keep_png)
    say("")
    summary(games, say)
    total = sum(f.stat().st_size for f in (Path(out) / "covers").glob("*/*.cvr"))
    say(f"\nCover pack: {total / 1e6:.1f} MB  ({time.time() - t0:.0f}s)")
    if report_path:
        Path(report_path).write_text("\n".join(report), "utf-8")
    return report


def main():
    ap = argparse.ArgumentParser(description="Builds a Cover Flow PSP cover pack.")
    ap.add_argument("--psp-root", help="a PSP memory stick (E:\\), scanned the way the PSP app does")
    ap.add_argument("--sources", help='a text file of "platform  folder" lines: game folders on this PC')
    ap.add_argument("--add", nargs=2, action="append", metavar=("PLATFORM", "FOLDER"),
                    help="a game folder on this PC: psp, ps1, gba (also .gb/.gbc), nes or hb")
    ap.add_argument("--out", help="the app's data folder (.../PSP/GAME/CoverFlowPSP/data)")
    ap.add_argument("--thumbs", default=str(CACHE / "thumbs"), help="where downloaded boxart is kept")
    ap.add_argument("--made", default=str(CACHE / "made"), help="where copies of the made covers go")
    ap.add_argument("--report", help="the report file (default: covers_report.txt in the app folder)")
    ap.add_argument("--offline", action="store_true", help="no downloads: covers from the games' own art")
    ap.add_argument("--snapshot", metavar="FILE", help="pack the databases for the Setup app, then stop")
    ap.add_argument("--use-snapshot", metavar="FILE", help="read the databases from a snapshot")
    args = ap.parse_args()

    if args.snapshot:
        make_snapshot(args.snapshot)
        return
    if not args.out or not (args.psp_root or args.sources or args.add):
        ap.error("say where the games are (--psp-root, --sources or --add) and where the pack goes (--out)")
    if args.use_snapshot:
        use_snapshot(args.use_snapshot)

    print("Scanning games...")
    games = []
    if args.psp_root:
        games, _ = scan_device(args.psp_root, print)
    if args.sources:
        games += scan(read_sources(args.sources), print)
    if args.add:
        games += scan([(p, f) for p, f in args.add], print)
    report = args.report or str(Path(args.out).resolve().parent / "covers_report.txt")
    build(games, args.out, args.thumbs, report, offline=args.offline, keep_png=args.made)


if __name__ == "__main__":
    main()

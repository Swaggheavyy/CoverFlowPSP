"""Decode .cvr textures back to PNG and lay them out on one sheet (for checking)."""
import struct, sys
from pathlib import Path
import numpy as np
from PIL import Image


def read_cvr(path):
    b = Path(path).read_bytes()
    assert b[:4] == b"CVR1"
    tw, th, iw, ih, side, _ = struct.unpack_from("<HHHHII", b, 4)
    px = np.frombuffer(b, dtype="<u2", offset=20, count=tw * th).reshape(th, tw)
    r = (px & 31) * 255 // 31
    g = ((px >> 5) & 63) * 255 // 63
    bl = (px >> 11) * 255 // 31
    img = Image.fromarray(np.dstack([r, g, bl]).astype(np.uint8), "RGB").crop((0, 0, iw, ih))
    return img, side


def sheet(files, out, cols=10, cell=(128, 224)):
    rows = (len(files) + cols - 1) // cols
    S = Image.new("RGB", (cols * (cell[0] + 6) + 6, rows * (cell[1] + 6) + 6), (30, 30, 34))
    for i, f in enumerate(files):
        img, side = read_cvr(f)
        x, y = 6 + (i % cols) * (cell[0] + 6), 6 + (i // cols) * (cell[1] + 6)
        S.paste(img, (x, y))
        sc = (side & 255, (side >> 8) & 255, (side >> 16) & 255)
        S.paste(sc, (x, y + cell[1] - 6, x + 20, y + cell[1]))
    S.save(out)
    print(out, S.size)


if __name__ == "__main__":
    out = sys.argv[1]
    files = sys.argv[2:]
    sheet(files, out)

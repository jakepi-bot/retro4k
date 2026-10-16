#!/usr/bin/env python3
"""Generate assets/Retro4K.icns.

Drawn from code like everything else in this project: no image editor, no
external asset. Re-parses its own output and asserts the container, the PNG
payloads and a few pixels of the master, so a silent encoding bug cannot ship.

  python3 scripts/make-icon-icns.py [--preview]
"""
import os
import struct
import sys
import zlib

MASTER = 1024
MARGIN = 96
RADIUS = 200

BG_TOP = (0x1E, 0x24, 0x33)
BG_BOT = (0x0A, 0x0C, 0x13)
BARS = [(0xE2, 0x3E, 0x32), (0x4A, 0x9E, 0xE2), (0xEC, 0xC4, 0x48)]
CAP = (0xF2, 0xF6, 0xFF)

BAR_W, BAR_H = 150, 470
BAR_GAP = 60
BAR_Y = (MASTER - BAR_H) // 2
BAR_R = 42

# ICNS chunk type -> pixel size, in the order macOS expects them
SIZES = [("icp4", 16), ("icp5", 32), ("ic07", 128),
         ("ic08", 256), ("ic09", 512), ("ic10", 1024)]


def rrect_sdf(px, py, x0, y0, x1, y1, r):
    cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
    hx, hy = (x1 - x0) / 2.0 - r, (y1 - y0) / 2.0 - r
    dx, dy = abs(px - cx) - hx, abs(py - cy) - hy
    ax, ay = max(dx, 0.0), max(dy, 0.0)
    return (ax * ax + ay * ay) ** 0.5 + min(max(dx, dy), 0.0) - r


def coverage(sdf):
    """1px antialiasing from a signed distance."""
    c = 0.5 - sdf
    return 0.0 if c < 0.0 else (1.0 if c > 1.0 else c)


class Canvas:
    def __init__(self, size):
        self.n = size
        self.r = bytearray(size * size)
        self.g = bytearray(size * size)
        self.b = bytearray(size * size)
        self.a = bytearray(size * size)

    def blend(self, i, r, g, b, cov):
        if cov <= 0.0:
            return
        if cov > 1.0:
            cov = 1.0
        da = self.a[i] / 255.0
        oa = cov + da * (1.0 - cov)
        if oa <= 0.0:
            return
        self.r[i] = int(round((r * cov + self.r[i] * da * (1.0 - cov)) / oa))
        self.g[i] = int(round((g * cov + self.g[i] * da * (1.0 - cov)) / oa))
        self.b[i] = int(round((b * cov + self.b[i] * da * (1.0 - cov)) / oa))
        self.a[i] = int(round(oa * 255.0))

    def rrect(self, x0, y0, x1, y1, r, colour, alpha=1.0):
        cr, cg, cb = colour
        for y in range(max(0, int(y0) - 2), min(self.n, int(y1) + 3)):
            base = y * self.n
            for x in range(max(0, int(x0) - 2), min(self.n, int(x1) + 3)):
                cov = coverage(rrect_sdf(x + 0.5, y + 0.5, x0, y0, x1, y1, r))
                if cov > 0.0:
                    self.blend(base + x, cr, cg, cb, cov * alpha)


def draw_master():
    c = Canvas(MASTER)
    x0, y0 = MARGIN, MARGIN
    x1, y1 = MASTER - MARGIN, MASTER - MARGIN

    # panel with a vertical gradient: draw it as thin bands, then clip by radius
    for y in range(y0, y1):
        t = (y - y0) / float(y1 - y0 - 1)
        col = tuple(int(BG_TOP[i] + (BG_BOT[i] - BG_TOP[i]) * t) for i in range(3))
        for x in range(x0, x1):
            cov = coverage(rrect_sdf(x + 0.5, y + 0.5, x0, y0, x1, y1, RADIUS))
            if cov > 0.0:
                c.blend(y * MASTER + x, col[0], col[1], col[2], cov)

    # three tiles, echoing the launcher
    total = len(BARS) * BAR_W + (len(BARS) - 1) * BAR_GAP
    bx = (MASTER - total) // 2
    for i, colour in enumerate(BARS):
        x = bx + i * (BAR_W + BAR_GAP)
        c.rrect(x, BAR_Y, x + BAR_W, BAR_Y + BAR_H, BAR_R, colour)
        # white cap at the top of each tile
        c.rrect(x + 26, BAR_Y + 30, x + BAR_W - 26, BAR_Y + 30 + 40, 20, CAP)

    # subtle scanlines across the panel
    for y in range(y0, y1):
        if (y - y0) % 6 == 0:
            for x in range(x0, x1):
                i = y * MASTER + x
                if c.a[i] > 0:
                    c.r[i] = int(c.r[i] * 0.86)
                    c.g[i] = int(c.g[i] * 0.86)
                    c.b[i] = int(c.b[i] * 0.86)
    return c


def downscale(src, size):
    """Alpha-weighted area average, so the rounded corners pick up no dark fringe."""
    out = Canvas(size)
    step = src.n / float(size)
    for y in range(size):
        y0 = int(y * step)
        y1 = max(y0 + 1, int((y + 1) * step))
        for x in range(size):
            x0 = int(x * step)
            x1 = max(x0 + 1, int((x + 1) * step))
            rs = gs = bs = asum = 0
            n = 0
            for yy in range(y0, y1):
                base = yy * src.n
                for xx in range(x0, x1):
                    i = base + xx
                    al = src.a[i]
                    rs += src.r[i] * al
                    gs += src.g[i] * al
                    bs += src.b[i] * al
                    asum += al
                    n += 1
            o = y * size + x
            if asum > 0:
                out.r[o] = min(255, rs // asum)
                out.g[o] = min(255, gs // asum)
                out.b[o] = min(255, bs // asum)
                out.a[o] = min(255, asum // n)
    return out


def png_bytes(c):
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))
    rows = []
    for y in range(c.n):
        o = y * c.n
        row = bytearray()
        for x in range(c.n):
            i = o + x
            row += bytes((c.r[i], c.g[i], c.b[i], c.a[i]))
        rows.append(bytes(row))
    raw = b"".join(b"\x00" + r for r in rows)
    ihdr = struct.pack(">IIBBBBB", c.n, c.n, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def build_icns(master):
    body = b""
    for tag, size in SIZES:
        payload = png_bytes(downscale(master, size))
        body += tag.encode() + struct.pack(">I", len(payload) + 8) + payload
    return b"icns" + struct.pack(">I", len(body) + 8) + body


def self_check(master, blob):
    """Re-parse what we just built and assert it is what we intended."""
    assert blob[:4] == b"icns", "bad magic"
    assert struct.unpack(">I", blob[4:8])[0] == len(blob), "declared length != actual"

    off, seen = 8, []
    while off < len(blob):
        tag = blob[off:off + 4].decode()
        ln = struct.unpack(">I", blob[off + 4:off + 8])[0]
        p = blob[off + 8:off + ln]
        assert p[:8] == b"\x89PNG\r\n\x1a\n", f"{tag}: not a PNG"
        w, h, depth, ctype = struct.unpack(">IIBB", p[16:26])
        assert depth == 8 and ctype == 6, f"{tag}: depth={depth} colourtype={ctype}"
        expect = dict(SIZES)[tag]
        assert (w, h) == (expect, expect), f"{tag}: {w}x{h} != {expect}"
        seen.append(tag)
        off += ln
    assert off == len(blob), "trailing bytes"
    assert seen == [t for t, _ in SIZES], f"chunks out of order: {seen}"

    # pixels of the master
    def at(x, y):
        i = y * MASTER + x
        return (master.r[i], master.g[i], master.b[i], master.a[i])

    assert at(4, 4)[3] == 0, "corner should be transparent"
    assert at(MASTER // 2, MASTER // 2)[3] > 200, "centre should be opaque"
    total = len(BARS) * BAR_W + (len(BARS) - 1) * BAR_GAP
    bx = (MASTER - total) // 2
    for i, colour in enumerate(BARS):
        cx = bx + i * (BAR_W + BAR_GAP) + BAR_W // 2
        cy = BAR_Y + BAR_H - 40
        got = at(cx, cy)
        for k in range(3):
            assert abs(got[k] - colour[k]) < 24, f"tile {i} colour {got} != {colour}"
    return seen


def preview(c, cols=48):
    ramp = " .:-=+*#%@"
    rows = int(cols * c.n / c.n / 2.1)
    for ry in range(rows):
        line = []
        for rx in range(cols):
            x = int((rx + 0.5) * c.n / cols)
            y = int((ry + 0.5) * c.n / rows)
            i = y * c.n + x
            lum = (c.r[i] * 299 + c.g[i] * 587 + c.b[i] * 114) // 1000
            if c.a[i] < 128:
                line.append(" ")
            else:
                line.append(ramp[min(9, lum * 9 // 255)])
        print("|" + "".join(line) + "|")


def main():
    master = draw_master()
    blob = build_icns(master)
    tags = self_check(master, blob)

    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                       "assets", "Retro4K.icns")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "wb") as f:
        f.write(blob)

    print(f"wrote {out}  ({len(blob)} bytes)")
    print(f"  chunks: {', '.join(tags)}")
    print("  self-check: PASSED")
    if "--preview" in sys.argv:
        print()
        preview(master)


if __name__ == "__main__":
    main()

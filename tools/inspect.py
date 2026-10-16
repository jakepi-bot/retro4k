#!/usr/bin/env python3
"""Inspect PPM frames dumped by retro4k.

Usage:
  inspect.py ascii <file.ppm> [cols]
  inspect.py diff  <a.ppm> <b.ppm>      # % of pixels that differ
  inspect.py stats <file.ppm>           # size, distinct colours
"""
import sys


def read_ppm(path):
    d = open(path, "rb").read()
    if d[:2] != b"P6":
        raise SystemExit(f"{path}: not a P6 PPM")
    parts = []
    i = 2
    while len(parts) < 3:
        while d[i:i + 1].isspace():
            i += 1
        j = i
        while not d[j:j + 1].isspace():
            j += 1
        parts.append(int(d[i:j]))
        i = j
    w, h, _maxv = parts
    return w, h, d[i + 1:]


def ascii_art(path, cols=100):
    w, h, px = read_ppm(path)
    ramp = " .:-=+*#%@"
    rows = max(1, int(cols * h / w / 2.1))
    out = []
    for ry in range(rows):
        line = []
        for rx in range(cols):
            x0 = rx * w // cols
            x1 = max(x0 + 1, (rx + 1) * w // cols)
            y0 = ry * h // rows
            y1 = max(y0 + 1, (ry + 1) * h // rows)
            tot = n = 0
            for y in range(y0, y1):
                base = y * w * 3
                for x in range(x0, x1):
                    o = base + x * 3
                    tot += (px[o] * 299 + px[o + 1] * 587 + px[o + 2] * 114) // 1000
                    n += 1
            line.append(ramp[min(9, (tot // n) * 9 // 255)])
        out.append("".join(line))
    return out


def diff_pct(a, b):
    wa, ha, pa = read_ppm(a)
    wb, hb, pb = read_ppm(b)
    if (wa, ha) != (wb, hb):
        return None
    n = wa * ha
    changed = 0
    for i in range(n):
        o = i * 3
        if pa[o:o + 3] != pb[o:o + 3]:
            changed += 1
    return 100.0 * changed / n


def stats(path):
    w, h, px = read_ppm(path)
    seen = set()
    for i in range(0, w * h * 3, 3):
        seen.add(px[i:i + 3])
    return w, h, len(seen)


def count_colors(path, wanted):
    w, h, px = read_ppm(path)
    counts = {k: 0 for k in wanted}
    for i in range(0, w * h * 3, 3):
        rgb = px[i:i + 3].hex()
        if rgb in counts:
            counts[rgb] += 1
    return counts


def layout_check(path):
    """Verify the launch screen's labels stay inside their tiles.

    The gutters between tiles must contain no text. Background stars are
    excluded (they are r==g with b==r+20). Returns the number of stray pixels.
    """
    w, h, px = read_ppm(path)

    def ink(x0, x1, y0, y1):
        c = 0
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                o = (y * w + x) * 3
                r, g, b = px[o], px[o + 1], px[o + 2]
                if r == g and b == r + 20:
                    continue          # a background star
                if r + g + b > 240:
                    c += 1
        return c

    bad = 0
    for g0, g1 in ((109, 113), (207, 211)):
        n = ink(g0, g1, 46, 156)
        print(f"  gutter {g0}-{g1}: {n} px  {'OVERFLOW' if n else 'clean'}")
        bad += n
    for x0, x1, label in ((0, 3, "left"), (316, 319, "right")):
        n = ink(x0, x1, 0, h - 1)
        print(f"  {label} margin: {n} px  {'OVERFLOW' if n else 'clean'}")
        bad += n
    return bad


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    if cmd == "ascii":
        cols = int(sys.argv[3]) if len(sys.argv) > 3 else 100
        for line in ascii_art(sys.argv[2], cols):
            print("|" + line + "|")
    elif cmd == "diff":
        d = diff_pct(sys.argv[2], sys.argv[3])
        print("size mismatch" if d is None else f"{d:.2f}% of pixels differ")
    elif cmd == "stats":
        w, h, n = stats(sys.argv[2])
        print(f"{w}x{h}, {n} distinct colours")
    elif cmd == "layout":
        sys.exit(1 if layout_check(sys.argv[2]) else 0)
    elif cmd == "colors":
        spec = sys.argv[3:]
        wanted = [a.split(":")[0].lower().lstrip("#") for a in spec]
        names = {a.split(":")[0].lower().lstrip("#"):
                 (a.split(":", 1)[1] if ":" in a else a) for a in spec}
        for k, v in count_colors(sys.argv[2], wanted).items():
            mark = "OK " if v > 0 else "MISSING"
            print(f"  {mark} {names[k]:<14} #{k}  {v} px")
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()

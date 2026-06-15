#!/usr/bin/env python3
"""Generate Nudge's app icon (multi-size .ico) with no external libraries.

Design: a rounded-square indigo badge with a subtle vertical gradient and a
white mouse-cursor arrow (dark halo for contrast). Rendered supersampled and
box-downsampled for smooth, anti-aliased edges.
"""
import struct, zlib, sys, os

SRC = os.path.join(os.path.dirname(__file__), "..", "src")

# Two badges: active (indigo) and paused (grey). (out_name, top, bottom, halo)
VARIANTS = [
    ("nudge.ico",        (0x6D, 0x5E, 0xF6), (0x42, 0x33, 0xC8), (0x23, 0x1A, 0x6B)),
    ("nudge_paused.ico", (0x9A, 0xA0, 0xA6), (0x5F, 0x63, 0x68), (0x32, 0x35, 0x38)),
]

# ---- design constants (all in normalized 0..1 icon space) ----
ARROW     = (0xFF, 0xFF, 0xFF)   # white cursor
MARGIN    = 0.045                # gap from icon edge to badge
CORNER    = 0.235                # badge corner radius

# classic pointer arrow, local coords (x right, y down), tip at top-left
_ARROW = [
    (0.00, 0.00), (0.00, 0.74), (0.205, 0.57), (0.31, 0.81),
    (0.41, 0.77), (0.305, 0.535), (0.57, 0.535),
]
_AH = 0.52                                   # arrow height as fraction of icon
_SCALE = _AH / 0.81
_AW = 0.57 * _SCALE
_OX = (1 - _AW) / 2 + 0.01
_OY = (1 - _AH) / 2
ARROW_PTS = [(_OX + x * _SCALE, _OY + y * _SCALE) for (x, y) in _ARROW]
# expanded copy (from centroid) to make the dark halo
_cx = sum(p[0] for p in ARROW_PTS) / len(ARROW_PTS)
_cy = sum(p[1] for p in ARROW_PTS) / len(ARROW_PTS)
HALO_PTS = [(_cx + (x - _cx) * 1.12, _cy + (y - _cy) * 1.12) for (x, y) in ARROW_PTS]


def in_poly(px, py, pts):
    inside = False
    n = len(pts)
    j = n - 1
    for i in range(n):
        xi, yi = pts[i]
        xj, yj = pts[j]
        if (yi > py) != (yj > py):
            xc = (xj - xi) * (py - yi) / (yj - yi) + xi
            if px < xc:
                inside = not inside
        j = i
    return inside


def in_round_rect(px, py, m, r):
    lo, hi = m, 1 - m
    if px < lo or px > hi or py < lo or py > hi:
        return False
    cx = min(max(px, lo + r), hi - r)
    cy = min(max(py, lo + r), hi - r)
    dx, dy = px - cx, py - cy
    return dx * dx + dy * dy <= r * r


def render(size, ss, bg_top, bg_bottom, halo):
    R = size * ss
    # premultiplied accumulators per final pixel
    out = bytearray(size * size * 4)
    inv = 1.0 / (ss * ss)
    for oy in range(size):
        for ox in range(size):
            ar = ag = ab = aa = 0.0
            for sy in range(ss):
                Y = oy * ss + sy
                ny = (Y + 0.5) / R
                for sx in range(ss):
                    X = ox * ss + sx
                    nx = (X + 0.5) / R
                    # layer 1: badge
                    r = g = b = a = 0.0
                    if in_round_rect(nx, ny, MARGIN, CORNER):
                        t = (ny - MARGIN) / (1 - 2 * MARGIN)
                        t = 0.0 if t < 0 else 1.0 if t > 1 else t
                        r = bg_top[0] + (bg_bottom[0] - bg_top[0]) * t
                        g = bg_top[1] + (bg_bottom[1] - bg_top[1]) * t
                        b = bg_top[2] + (bg_bottom[2] - bg_top[2]) * t
                        a = 255.0
                    # layer 2: halo, then cursor (only paint over badge)
                    if a > 0:
                        if in_poly(nx, ny, HALO_PTS):
                            r, g, b = halo
                        if in_poly(nx, ny, ARROW_PTS):
                            r, g, b = ARROW
                    # accumulate premultiplied
                    ar += r * a; ag += g * a; ab += b * a; aa += a
            A = aa * inv
            if A > 0.5:
                R8 = int(ar / aa + 0.5)
                G8 = int(ag / aa + 0.5)
                B8 = int(ab / aa + 0.5)
            else:
                R8 = G8 = B8 = 0
            i = (oy * size + ox) * 4
            out[i] = R8 & 255; out[i+1] = G8 & 255; out[i+2] = B8 & 255
            out[i+3] = int(A + 0.5) & 255
    return out  # RGBA, top-down


def png_bytes(rgba, size):
    raw = bytearray()
    for y in range(size):
        raw.append(0)  # filter: none
        raw += rgba[y*size*4:(y+1)*size*4]
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def bmp_bytes(rgba, size):
    # BITMAPINFOHEADER, 32bpp BGRA bottom-up, + 1bpp AND mask
    hdr = struct.pack("<IiiHHIIiiII", 40, size, size*2, 1, 32, 0, 0, 0, 0, 0, 0)
    body = bytearray()
    for y in range(size-1, -1, -1):
        for x in range(size):
            i = (y*size + x)*4
            body += bytes((rgba[i+2], rgba[i+1], rgba[i+0], rgba[i+3]))  # BGRA
    # AND mask: 1 = transparent. rows padded to 32 bits.
    rowbytes = ((size + 31)//32)*4
    mask = bytearray()
    for y in range(size-1, -1, -1):
        row = bytearray(rowbytes)
        for x in range(size):
            if rgba[(y*size+x)*4+3] < 128:
                row[x>>3] |= (0x80 >> (x & 7))
        mask += row
    return bytes(hdr) + bytes(body) + bytes(mask)


def build_ico(out_name, bg_top, bg_bottom, halo):
    sizes = [16, 32, 48, 256]
    entries = []
    for s in sizes:
        ss = 4 if s <= 64 else 3
        sys.stderr.write(f"  {out_name}: rendering {s}x{s} (ss={ss})...\n"); sys.stderr.flush()
        rgba = render(s, ss, bg_top, bg_bottom, halo)
        data = png_bytes(rgba, s) if s == 256 else bmp_bytes(rgba, s)
        entries.append((s, data))
    n = len(entries)
    out = bytearray(struct.pack("<HHH", 0, 1, n))
    offset = 6 + 16*n
    dirs = bytearray()
    blob = bytearray()
    for (s, data) in entries:
        wb = 0 if s == 256 else s
        dirs += struct.pack("<BBBBHHII", wb, wb, 0, 0, 1, 32, len(data), offset)
        blob += data
        offset += len(data)
    out += dirs + blob
    path = os.path.join(SRC, out_name)
    os.makedirs(SRC, exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)
    sys.stderr.write(f"wrote {path} ({len(out)} bytes, {n} sizes)\n")


def main():
    for (name, top, bottom, halo) in VARIANTS:
        build_ico(name, top, bottom, halo)


if __name__ == "__main__":
    main()

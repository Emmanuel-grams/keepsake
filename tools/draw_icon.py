"""Keepsake's icons, from the Clip lock: a padlock whose top is a clipboard's clip, holding lines of text, in the EG
family's materials (the dark glass tile, the orange, grey and white parts, and their bevels).

    python tools/draw_icon.py      writes, in assets/:
        keepsake.ico, .svg, .png           the app's icon (the .png is 512 px)
        keepsake-light.ico, .svg, .png     the same on the orange tile, for Windows' light mode
        keepsake-file.ico                  Keepsake's own files: a page with the app's tile on it
    and preview/names-and-icons/keepsake-final.png: every size, as it is and enlarged, to check the pixels

Run it only when the design changes: the results are kept, and the build takes them from assets/ (the installer's
pictures are made from keepsake.png by tools/makeicon.cpp). It needs Microsoft Edge or Chrome, which renders the SVG
filters, and nothing beyond Python. Up to 48 px the icon is drawn on whole pixels, from a table; larger, it's the
full artwork, scaled.
"""
import base64
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from draw_concepts import FONTS, Icon, browser, f, rect, tile_path  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
PREVIEW = ROOT / "preview" / "names-and-icons"
SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)

# Up to 48 px, in whole pixels of that size: the tile's inset; the lock's body (x1, y1, x2, y2, corner); its shackle,
# as an arch (left leg's centre, right leg's centre, the arch's centre height, width) or, below 16 px, as pixels
# [(x1, y1, x2, y2)]; the clip (x1, y1, x2, y2, corner) and the slot in it, where there's room; the rows of text
# (x, y, width, height). 10, 12 and 14 px are only for the tile on the file's page.
SMALL = {
    10: (0, (2, 5, 8, 9, 1), [(3, 2, 4, 5), (6, 2, 7, 5), (4, 1, 6, 2)], (4, 4, 6, 6, .5), None, [(3, 7, 4, 1)]),
    12: (0, (2, 6, 10, 11, 1.2), [(3, 3, 4, 6), (8, 3, 9, 6), (4, 2, 8, 3)], (5, 5, 7, 7, .5), None, [(4, 8, 4, 1)]),
    14: (0, (2, 7, 12, 13, 1.5), [(4, 3, 5, 7), (9, 3, 10, 7), (5, 2, 9, 3)], (6, 6, 8, 8, .5), None,
         [(4, 9, 6, 1), (4, 11, 4, 1)]),
    16: (0, (3, 7, 13, 14, 1.5), (5, 11, 5, 2), (6, 6, 10, 8, .5), None, [(5, 10, 6, 1), (5, 12, 4, 1)]),
    20: (0, (4, 9, 16, 17, 2), (7, 13, 6, 2), (8, 8, 12, 10, .5), None, [(6, 12, 8, 1), (6, 14, 5, 1)]),
    24: (0, (5, 11, 19, 21, 2.5), (8, 16, 7, 2), (10, 10, 14, 12, .5), None,
         [(8, 14, 8, 1), (8, 16, 8, 1), (8, 18, 5, 1)]),
    32: (1, (7, 15, 25, 27, 3.5), (11, 21, 10, 2), (13, 13, 19, 17, 1), (15, 14, 17, 15),
         [(10, 19, 12, 2), (10, 23, 8, 2)]),
    40: (1, (9, 20, 31, 36, 4), (13.5, 26.5, 13, 3), (16, 18, 24, 22, 1.5), (18, 19, 22, 20),
         [(13, 24, 14, 2), (13, 28, 14, 2), (13, 32, 9, 2)]),
    48: (2, (10, 24, 38, 42, 5), (15.5, 32.5, 16, 3), (19, 21, 29, 27, 2), (21, 22, 27, 24),
         [(15, 30, 18, 2), (15, 34, 18, 2), (15, 38, 11, 2)]),
}

# Keepsake's files: a page with its corner turned down and the app's tile on it. Up to 64 px, in whole pixels: the
# page (x1, y1, x2, y2), the turned corner, the border, and the tile's size and place (x, y). Larger, on the 256 grid.
FILE = {
    16: ((2, 0, 14, 16), 4, 1, 10, (3, 5)),
    20: ((3, 0, 17, 20), 5, 1, 12, (4, 7)),
    24: ((3, 0, 21, 24), 6, 1, 14, (5, 9)),
    32: ((5, 1, 27, 31), 7, 1, 16, (8, 13)),
    40: ((6, 1, 34, 39), 9, 1, 20, (10, 17)),
    48: ((7, 1, 41, 47), 10, 1, 24, (12, 21)),
    64: ((10, 2, 54, 62), 13, 2, 32, (16, 26)),
}
FILE_LARGE = ((40, 20, 216, 240), 52, 6, 144, (56, 84))


class Lock(Icon):
    """The family's parts, without bevels or glow where there's no room for them, and with a grey shackle."""

    def __init__(self, light, uid, small=False):
        super().__init__(light, uid)
        self.small, self.fx = small, True

    def bevel(self, *a, **k):
        return super().bevel(*a, **k) if self.fx else "none"

    def glow(self, cx=104, cy=134):
        if self.fx:
            super().glow(cx, cy)

    def shackle(self, d, width=None, y1=40, y2=140):
        """The grey part: an arch drawn as a line of this width, or, without a width, filled pixels."""
        if self.light:
            paint, flt = "#fff", ""
            opacity = .6 if self.small else .5
        else:
            stops = [(0, "#a0a0ab"), (1, "#74747f")] if self.small else [(0, "#9a9aa5"), (1, "#5a5a64")]
            paint, flt, opacity = self.linear(stops, 128, y1, 128, y2), f'filter="{self.bevel("#000", .35, .45, .45)}"', 1
        how = (f'fill="none" stroke="{paint}" stroke-opacity="{opacity}" stroke-width="{f(width)}"' if width
               else f'fill="{paint}" fill-opacity="{opacity}"')
        self.body += f'<path d="{d}" {how} {flt}/>'

    def rows(self, rows, extra=""):
        if not self.small:
            return super().rows(rows, extra)
        color, op = ("#b22c08", .6) if self.light else ("#2a2a2f", .8)
        for x, y, w, h in rows:
            self.body += f'<rect x="{f(x)}" y="{f(y)}" width="{f(w)}" height="{f(h)}" fill="{color}" opacity="{op}"/>'

    def svg(self, size, inset=12.0, radius=56.0, rim=6.0, place=None):
        tile = tile_path(inset, radius)
        if self.light:
            back = (f'<path d="{tile}" fill="{self.linear([(0, "#ffb066"), (.45, "#ff7a3d"), (1, "#e23a1c")], 60, 6, 196, 250)}"/>'
                    f'<path d="{tile}" fill="{self.radial([(0, "#fff", .22), (1, "#fff", 0)], 84, 0, 180)}"/>')
            stops = [(0, "#fff", .75), (.4, "#fff", .16), (.7, "#fff", .06), (1, "#fff", .34)]
        else:
            back = (f'<path d="{tile}" fill="{self.linear([(0, "#3a3a41"), (.45, "#222226"), (1, "#131315")], 128, 10, 128, 246)}"/>'
                    f'<path d="{tile}" fill="{self.radial([(0, "#fff", .10), (1, "#fff", 0)], 96, 0, 190)}"/>')
            stops = ([(0, "#fff", .5), (.4, "#fff", .22), (.7, "#fff", .18), (1, "#fff", .34)] if self.small else
                     [(0, "#fff", .62), (.35, "#fff", .16), (.65, "#fff", .10), (1, "#fff", .34)])
        rim_paint = self.linear(stops, 40, 10, 216, 246)
        clip = self._add("clipPath", "", f'<path d="{tile}"/>')
        head = (f'<svg x="{f(place[0])}" y="{f(place[1])}" width="{f(place[2])}" height="{f(place[2])}" viewBox="0 0 256 256">'
                if place else f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">')
        return (f'{head}<defs>{self.defs}</defs><g clip-path="{clip}">{back}{self.body}'
                f'<path d="{tile}" fill="none" stroke="{rim_paint}" stroke-width="{f(rim)}"/></g></svg>')


def artwork(i):
    """The full drawing, on the 256 grid: 64 px and up."""
    i.glow(128, 166)
    i.shackle("M88 124 L88 94 A40 40 0 0 1 168 94 L168 124", 18, 50, 124)
    i.warm(rect(54, 114, 202, 218, 26), 114, 218)
    i.key(rect(102, 100, 154, 128, 10) + " " + rect(116, 108, 140, 118, 5), 100, 128, 'fill-rule="evenodd"')
    i.rows([(80, 150, 96, 10), (80, 172, 96, 10), (80, 194, 54, 10)])


def lock(size, light, uid, place=None):
    """The app's icon as it should look at this size, as SVG; with place (x, y, size), to go inside another."""
    table = SMALL.get(size)
    if not table:
        i = Lock(light, uid)
        artwork(i)
        return i.svg(size, place=place)
    i = Lock(light, uid, small=True)
    i.fx = size >= 32  # bevels, shadows and the glow need room
    u = 256 / size

    def s(*v):
        return [x * u for x in v]
    inset, (x1, y1, x2, y2, r), shackle, (cx1, cy1, cx2, cy2, cr), slot, rows = table
    i.glow(128, 166)
    if isinstance(shackle, list):
        i.shackle(" ".join(rect(*s(*p), 0) for p in shackle), None, *s(1, y1))
    else:
        left, right, cy, w = shackle
        a = (right - left) / 2
        ll, rr, top, foot, ra = s(left, right, cy, y1 + 1, a)
        i.shackle(f"M{f(ll)} {f(foot)} L{f(ll)} {f(top)} A{f(ra)} {f(ra)} 0 0 1 {f(rr)} {f(top)} L{f(rr)} {f(foot)}",
                  w * u, *s(cy - a - w / 2, y1))
    i.warm(rect(*s(x1, y1, x2, y2, r)), *s(y1, y2))
    clip = rect(*s(cx1, cy1, cx2, cy2, cr))
    if slot:
        clip += " " + rect(*s(*slot), 0)
    i.key(clip, *s(cy1, cy2), 'fill-rule="evenodd"')
    i.rows([s(*row) for row in rows])
    return i.svg(size, inset * u, 56 if size > 24 else 52, max(6, 2 * u * (.75 if size > 24 else .9)), place)


def file_icon(size, uid):
    """A page with the corner turned down, and the app's tile on it."""
    if size in FILE:
        (x1, y1, x2, y2), fold, line, tile, (tx, ty) = FILE[size]
        u = 256 / size
        x1, y1, x2, y2, fold, line, tile, tx, ty = (v * u for v in (x1, y1, x2, y2, fold, line, tile, tx, ty))
        inner = lock(round(tile / u), False, uid + "t", (tx, ty, tile))
        corner = 0
    else:
        (x1, y1, x2, y2), fold, line, tile, (tx, ty) = FILE_LARGE
        inner = lock(round(tile * size / 256), False, uid + "t", (tx, ty, tile))
        corner = 12
    h = line / 2  # the border is drawn on whole pixels: its middle is half its width in
    a, b, c, d = x1 + h, y1 + h, x2 - h, y2 - h
    page = (f"M{f(a + corner)} {f(b)} L{f(c - fold)} {f(b)} L{f(c)} {f(b + fold)} L{f(c)} {f(d - corner)} "
            f"Q{f(c)} {f(d)} {f(c - corner)} {f(d)} L{f(a + corner)} {f(d)} Q{f(a)} {f(d)} {f(a)} {f(d - corner)} "
            f"L{f(a)} {f(b + corner)} Q{f(a)} {f(b)} {f(a + corner)} {f(b)} Z")
    turned = f"M{f(c - fold)} {f(b)} L{f(c - fold)} {f(b + fold)} L{f(c)} {f(b + fold)} Z"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">'
            f'<path d="{page}" fill="#f6f6f8" stroke="#a5a5ae" stroke-width="{f(line)}" stroke-linejoin="round"/>'
            f'<path d="{turned}" fill="#dcdce2" stroke="#a5a5ae" stroke-width="{f(line)}" stroke-linejoin="round"/>'
            f'{inner}</svg>')


# ---- drawing them: Edge puts every image on one transparent page; Python cuts them out

def screenshot(html, width, height, path, transparent=True):
    path.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        page = Path(tmp, "page.html")
        page.write_text(html, encoding="utf-8")
        subprocess.run([browser(), "--headless=new", "--disable-gpu", "--no-first-run", "--hide-scrollbars",
                        f"--user-data-dir={Path(tmp, 'profile')}", "--force-device-scale-factor=1",
                        "--allow-file-access-from-files"]
                       + (["--default-background-color=00000000"] if transparent else [])
                       + [f"--window-size={width},{height}", f"--screenshot={path}", page.as_uri()],
                       check=True, timeout=120, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        # Edge's starter can return before the page is drawn: the page stays until the picture is there, whole
        last = -1
        for _ in range(600):
            n = path.stat().st_size if path.exists() else 0
            if n and n == last:
                break
            last = n
            time.sleep(.25)
        else:
            sys.exit(f"{path} wasn't drawn")


def read_png(data):
    """(width, height, RGBA rows) of an 8-bit PNG, as Edge writes them."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, idat, palette = 8, b"", None
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    if depth != 8 or ctype not in (2, 6) or interlace:
        sys.exit(f"can't read this PNG (depth {depth}, colour type {ctype})")
    bpp = 4 if ctype == 6 else 3
    raw, stride = zlib.decompress(idat), w * bpp
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(h):
        kind, line = raw[p], bytearray(raw[p + 1:p + 1 + stride])
        p += stride + 1
        if kind == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif kind == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif kind == 3:
            for x in range(stride):
                line[x] = (line[x] + ((line[x - bpp] if x >= bpp else 0) + prev[x]) // 2) & 255
        elif kind == 4:
            for x in range(stride):
                a, b, c = (line[x - bpp], prev[x], prev[x - bpp]) if x >= bpp else (0, prev[x], 0)
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    if bpp == 3:
        rows = [bytearray(b"".join(bytes(r[x:x + 3]) + b"\xff" for x in range(0, stride, 3))) for r in rows]
    return w, h, rows


def write_png(w, h, rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def render(jobs):
    """{key: (svg, size)} -> {key: PNG bytes}, all drawn on one page and cut out."""
    html, rects, x, y, row, width = "", {}, 0, 0, 0, 1100
    for key, (svg, size) in sorted(jobs.items(), key=lambda j: -j[1][1]):
        if x + size > width:
            x, y, row = 0, y + row + 8, 0
        html += f'<div style="position:absolute;left:{x}px;top:{y}px;line-height:0">{svg}</div>'
        rects[key] = (x, y, size)
        x, row = x + size + 8, max(row, size)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        shot = Path(tmp, "icons.png")
        screenshot(f"<!doctype html><meta charset=utf-8><style>body{{margin:0}}</style>{html}", width, y + row, shot)
        w, h, rows = read_png(shot.read_bytes())
    return {k: write_png(n, n, [r[rx * 4:(rx + n) * 4] for r in rows[ry:ry + n]]) for k, (rx, ry, n) in rects.items()}


def write_ico(path, pngs):
    """An .ico of PNG images, as Windows Vista and later read them: [(size, PNG bytes)]."""
    out, offset = struct.pack("<HHH", 0, 1, len(pngs)), 6 + 16 * len(pngs)
    for n, data in pngs:
        out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    path.write_bytes(out + b"".join(d for _, d in pngs))


def proof(images):
    """A page to check the result: each size as it is, and the small ones enlarged to see their pixels."""
    def img(key, zoom=1):
        n = key[-1]
        uri = "data:image/png;base64," + base64.b64encode(images[key]).decode()
        return f'<img src="{uri}" width="{n * zoom}" height="{n * zoom}">'

    def strip(kind, label, bg, text):
        ones = "".join(f'<div class=c>{img((kind, n))}<span>{n}</span></div>' for n in SIZES[:-1] if n <= 128)
        big = "".join(f'<div class=c>{img((kind, n), 6 if n <= 24 else 4 if n <= 32 else 3)}<span>{n} × '
                      f'{6 if n <= 24 else 4 if n <= 32 else 3}</span></div>' for n in (16, 20, 24, 32, 48))
        return (f'<section style="background:{bg};color:{text}"><h2>{label}</h2><div class=r>{img((kind, 256))}'
                f'<div><div class=r>{ones}</div><div class="r z">{big}</div></div></div></section>')
    css = (f"@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-Regular.ttf'); }}"
           f"@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-SemiBold.ttf'); font-weight: 600; }}"
           "body { margin: 0; font-family: Tessel, 'Segoe UI', sans-serif; width: 1440px; }"
           "section { padding: 28px 40px; } h2 { font-size: 20px; font-weight: 600; margin: 0 0 18px; }"
           ".r { display: flex; align-items: flex-end; gap: 22px; } .z { margin-top: 26px; }"
           ".c { display: flex; flex-direction: column; align-items: center; gap: 8px; font-size: 12px; opacity: .9; }"
           "img { image-rendering: pixelated; }")
    return ("<!doctype html><meta charset=utf-8><style>" + css + "</style>"
            + strip("app", "Keepsake, on Windows' dark taskbar", "#1c1c1f", "#e6e6ea")
            + strip("app", "Keepsake, on the light taskbar", "#f0f0f3", "#1d1d22")
            + strip("light", "On the orange tile (Windows' light mode)", "#f6f6f8", "#1d1d22")
            + strip("file", "A Keepsake file, in File Explorer", "#ffffff", "#1d1d22")
            + strip("file", "A Keepsake file, in File Explorer's dark mode", "#191919", "#e6e6ea"))


def main():
    ASSETS.mkdir(exist_ok=True)
    jobs = {}
    for n in SIZES + (512,):
        jobs["app", n] = (lock(n, False, f"d{n}_"), n)
        jobs["light", n] = (lock(n, True, f"l{n}_"), n)
    for n in SIZES:
        jobs["file", n] = (file_icon(n, f"f{n}_"), n)
    images = render(jobs)
    for kind, name in (("app", "keepsake"), ("light", "keepsake-light")):
        write_ico(ASSETS / f"{name}.ico", [(n, images[kind, n]) for n in SIZES])
        (ASSETS / f"{name}.png").write_bytes(images[kind, 512])
        (ASSETS / f"{name}.svg").write_text(lock(512, kind == "light", "e"), encoding="utf-8")
        print("wrote", ASSETS / f"{name}.ico")
    write_ico(ASSETS / "keepsake-file.ico", [(n, images["file", n]) for n in SIZES])
    print("wrote", ASSETS / "keepsake-file.ico")
    PREVIEW.mkdir(parents=True, exist_ok=True)
    screenshot(proof(images), 1440, 2200, PREVIEW / "keepsake-final.png", transparent=False)
    print("wrote", PREVIEW / "keepsake-final.png")


if __name__ == "__main__":
    main()

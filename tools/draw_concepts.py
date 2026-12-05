"""Nine names and icons for the clipboard manager, to choose from. The icons are drawn in the EG family's grammar, as
Freepad's and EG Player's are (tools/draw_icon.py in Freepad): the same dark glass tile, an orange part, a grey part
with rows of text and a white part between or over them; on an orange tile for Windows' light mode.

    python tools/draw_concepts.py        writes preview/names-and-icons: sheet-dark.png, sheet-light.png, and each
                                         icon as <name>.svg and <name>-light.svg

Needs only Python and Microsoft Edge (or Chrome), which renders the SVG filters and EG Tessel.
"""
import math
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "preview" / "names-and-icons"
FONTS = (ROOT.parent / "EG font family" / "fonts" / "EG-Tessel" / "TTF").as_uri()


def f(v):
    return f"{v:.2f}".rstrip("0").rstrip(".")


def tile_path(inset=12.0, r=56.0):
    """Rounded square with continuous-curvature corners (as Freepad's)."""
    w = 256 - 2 * inset
    curve = [(1.52866483, 0), (1.08849323, 0), (.86840689, 0), (.66993427, .065496), (.63149399, .074911),
             (.37282392, .16905899), (.16905899, .37282392), (.074911, .63149399), (0, .86840689), (0, 1.08849323),
             (0, 1.52866483)]

    def corner(turns):
        out = []
        for dx, dy in curve:
            x, y = w / 2 - dx * r, dy * r - w / 2
            for _ in range(turns):
                x, y = -y, x
            out.append(f"{f(x + 128)} {f(y + 128)}")
        return "L{} C{} {} {} L{} C{} {} {} C{} {} {}".format(*out)
    return "M" + " ".join(corner(k) for k in range(4))[1:] + " Z"


def poly(pts):
    """Polygon with a radius per corner: (x, y, r)."""
    out = []
    for i, (x, y, r) in enumerate(pts):
        (x0, y0, _), (x1, y1, _) = pts[i - 1], pts[(i + 1) % len(pts)]
        ax, ay, bx, by = x0 - x, y0 - y, x1 - x, y1 - y
        la, lb = math.hypot(ax, ay), math.hypot(bx, by)
        ang = math.acos(max(-1, min(1, (ax * bx + ay * by) / la / lb)))
        d = min(r / math.tan(ang / 2), la * .49, lb * .49)
        r = d * math.tan(ang / 2)
        out.append(f"{'L' if out else 'M'}{f(x + ax / la * d)} {f(y + ay / la * d)} A{f(r)} {f(r)} 0 0 "
                   f"{1 if ax * by - ay * bx < 0 else 0} {f(x + bx / lb * d)} {f(y + by / lb * d)}")
    return " ".join(out) + " Z"


def rect(x1, y1, x2, y2, r):
    return poly([(x1, y1, r), (x2, y1, r), (x2, y2, r), (x1, y2, r)])


def circle(cx, cy, r):
    return f"M{f(cx - r)} {f(cy)} A{f(r)} {f(r)} 0 1 0 {f(cx + r)} {f(cy)} A{f(r)} {f(r)} 0 1 0 {f(cx - r)} {f(cy)} Z"


class Icon:
    """One icon's SVG, built from the family's three parts: warm (orange), cool (grey) and key (white)."""

    def __init__(self, light, uid):
        self.light, self.uid, self.defs, self.n, self.body = light, uid, "", 0, ""

    def _add(self, tag, attrs, inner):
        self.n += 1
        self.defs += f'<{tag} id="{self.uid}{self.n}" {attrs}>{inner}</{tag}>'
        return f"url(#{self.uid}{self.n})"

    def linear(self, stops, x1, y1, x2, y2):
        inner = "".join(f'<stop offset="{o}" stop-color="{c}" stop-opacity="{(a or [1])[0]}"/>' for o, c, *a in stops)
        return self._add("linearGradient", f'gradientUnits="userSpaceOnUse" x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" '
                                            f'y2="{f(y2)}"', inner)

    def radial(self, stops, cx, cy, r):
        inner = "".join(f'<stop offset="{o}" stop-color="{c}" stop-opacity="{(a or [1])[0]}"/>' for o, c, *a in stops)
        return self._add("radialGradient", f'gradientUnits="userSpaceOnUse" cx="{cx}" cy="{cy}" r="{r}"', inner)

    def blur(self, sd):
        return self._add("filter", 'filterUnits="userSpaceOnUse" x="-60" y="-60" width="376" height="376" '
                         'color-interpolation-filters="sRGB"', f'<feGaussianBlur stdDeviation="{sd}"/>')

    def bevel(self, lo, hi_op, lo_op, sh, shc="#000", d=1.0, sdy=6, sblur=7):
        """Lit top edge, shaded bottom edge and two drop shadows (contact + ambient), as Freepad's."""
        def edge(dx, dy, color, op, name):
            return (f'<feOffset in="b" dx="{f(dx)}" dy="{f(dy)}" result="o"/><feComposite in="SourceAlpha" in2="o" '
                    f'operator="out" result="m"/><feFlood flood-color="{color}" flood-opacity="{op}"/>'
                    f'<feComposite in2="m" operator="in" result="{name}"/>')

        def shadow(blur, dy, op, name):
            return (f'<feGaussianBlur in="SourceAlpha" stdDeviation="{blur}"/><feOffset dy="{dy}" result="s"/>'
                    f'<feFlood flood-color="{shc}" flood-opacity="{op:.2f}"/><feComposite in2="s" operator="in" '
                    f'result="{name}"/>')
        return self._add(
            "filter", 'filterUnits="userSpaceOnUse" x="-40" y="-40" width="336" height="336" '
                      'color-interpolation-filters="sRGB"',
            f'<feGaussianBlur in="SourceAlpha" stdDeviation="{f(1.3 * d)}" result="b"/>'
            + edge(.6 * d, 2.4 * d, "#fff", hi_op, "hi") + edge(-.6 * d, -3.12 * d, lo, lo_op, "lo")
            + shadow(sblur, sdy, sh, "sa") + shadow(1.6, 1.6, sh * .7, "sb")
            + '<feMerge>' + "".join(f'<feMergeNode in="{n}"/>' for n in ("sa", "sb", "SourceGraphic", "lo", "hi"))
            + '</feMerge>')

    # ---- the three parts
    def warm(self, d, y1=56, y2=210, extra=""):
        if self.light:
            fill, flt = self.linear([(0, "#fff"), (1, "#ffeadf")], 128, y1, 128, y2), self.bevel("#e9b79f", 1, .6, .42, "#8a1e00")
        else:
            fill = self.linear([(0, "#ffb070"), (.45, "#ff7a3d"), (1, "#ee4a1c")], 80, y1, 140, y2)
            flt = self.bevel("#8a1e00", .75, .55, .5)
        self.body += f'<path d="{d}" fill="{fill}" filter="{flt}" {extra}/>'

    def cool(self, d, extra=""):
        if self.light:
            self.body += f'<path d="{d}" fill="#fff" opacity=".42" {extra}/>'
        else:
            fill = self.linear([(0, "#8d8d98"), (1, "#5a5a64")], 128, 56, 128, 210)
            self.body += f'<path d="{d}" fill="{fill}" filter="{self.bevel("#000", .35, .45, .45)}" {extra}/>'

    def _key_paint(self, y1, y2):
        if self.light:
            return (self.linear([(0, "#3a3a41"), (1, "#17171a")], 128, y1, 128, y2),
                    self.bevel("#000", .35, .4, .4, "#7a1a00", d=.7, sdy=3, sblur=4))
        return (self.linear([(0, "#fff"), (1, "#c4c4cd")], 128, y1, 128, y2),
                self.bevel("#5c5c68", .9, .5, .55, d=.7, sdy=3, sblur=4))

    def key(self, d, y1=30, y2=226, extra=""):
        paint, flt = self._key_paint(y1, y2)
        self.body += f'<path d="{d}" fill="{paint}" filter="{flt}" {extra}/>'

    def key_line(self, d, width, y1=30, y2=226, cap="round"):
        paint, flt = self._key_paint(y1, y2)
        self.body += (f'<path d="{d}" fill="none" stroke="{paint}" stroke-width="{width}" stroke-linecap="{cap}" '
                      f'stroke-linejoin="round" filter="{flt}"/>')

    def rows(self, rows, extra=""):
        color, op = ("#b22c08", .55) if self.light else ("#2a2a2f", .75)
        for x, y, w, h in rows:
            self.body += (f'<rect x="{f(x)}" y="{f(y)}" width="{f(w)}" height="{f(h)}" rx="{f(min(h / 2, 4.5))}" '
                          f'fill="{color}" opacity="{op}" {extra}/>')

    def band(self, x, y, w, h):
        self.body += f'<rect x="{f(x)}" y="{f(y)}" width="{f(w)}" height="{f(h)}" fill="{"#ff9a5c" if self.light else "#ff7a3d"}" opacity=".9"/>'

    def glow(self, cx=104, cy=134):
        if not self.light:
            self.body += f'<ellipse cx="{cx}" cy="{cy}" rx="62" ry="66" fill="#ff6a2b" opacity=".30" filter="{self.blur(26)}"/>'

    def svg(self, size):
        tile = tile_path()
        if self.light:
            back = (f'<path d="{tile}" fill="{self.linear([(0, "#ffb066"), (.45, "#ff7a3d"), (1, "#e23a1c")], 60, 6, 196, 250)}"/>'
                    f'<path d="{tile}" fill="{self.radial([(0, "#fff", .22), (1, "#fff", 0)], 84, 0, 180)}"/>')
            rim = self.linear([(0, "#fff", .75), (.4, "#fff", .16), (.7, "#fff", .06), (1, "#fff", .34)], 40, 10, 216, 246)
        else:
            back = (f'<path d="{tile}" fill="{self.linear([(0, "#3a3a41"), (.45, "#222226"), (1, "#131315")], 128, 10, 128, 246)}"/>'
                    f'<path d="{tile}" fill="{self.radial([(0, "#fff", .10), (1, "#fff", 0)], 96, 0, 190)}"/>')
            rim = self.linear([(0, "#fff", .62), (.35, "#fff", .16), (.65, "#fff", .10), (1, "#fff", .34)], 40, 10, 216, 246)
        clip = self._add("clipPath", "", f'<path d="{tile}"/>')
        return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">'
                f'<defs>{self.defs}</defs><g clip-path="{clip}">{back}{self.body}'
                f'<path d="{tile}" fill="none" stroke="{rim}" stroke-width="6"/></g></svg>')


# ---- the nine: each draws on an Icon

def clasp(i):
    """A clipboard split by its own clip: the clip holds it, and closes it."""
    i.glow()
    i.cool(poly([(143, 66, 4), (196, 66, 20), (196, 214, 20), (143, 214, 4)]))
    i.rows([(155, 102, 29, 9), (155, 130, 29, 9), (155, 158, 29, 9), (155, 186, 18, 9)])
    i.warm(poly([(60, 66, 20), (113, 66, 4), (113, 214, 4), (60, 214, 20)]), 66, 214)
    i.key(rect(121, 70, 135, 226, 7))
    i.key(rect(90, 32, 166, 80, 16) + " " + rect(112, 46, 144, 62, 8), 32, 80, 'fill-rule="evenodd"')


def sheaf(i):
    """Pages fanned out and tied together by a band."""
    i.glow(110, 140)
    i.cool(rect(92, 50, 198, 194, 18), 'transform="rotate(9 145 122)"')
    i.rows([(160, 84, 26, 9), (160, 110, 26, 9), (160, 136, 18, 9)], 'transform="rotate(9 145 122)"')
    i.warm(rect(58, 62, 164, 208, 18), 62, 208, 'transform="rotate(-7 111 135)"')
    i.key(rect(102, 34, 120, 228, 8), extra='transform="rotate(-7 111 135)"')
    # the band's buckle
    i.body +=(f'<rect x="102" y="122" width="18" height="18" rx="3" fill="{"#ff9a5c" if i.light else "#ff7a3d"}" '
               f'transform="rotate(-7 111 135)"/>')


def cairn(i):
    """Copies stacked like the stones of a cairn, on a marker staff."""
    i.glow(104, 150)
    stones = [(56, 166, 200, 214, 22), (72, 114, 184, 158, 20), (90, 62, 166, 106, 18)]
    for x1, y1, x2, y2, r in stones:
        i.cool(poly([(136, y1, 3), (x2, y1, r), (x2, y2, r), (136, y2, 3)]))
    i.rows([(146, 186, 36, 8), (146, 132, 24, 8), (146, 80, 12, 8)])
    for x1, y1, x2, y2, r in stones:
        i.warm(poly([(x1, y1, r), (120, y1, 3), (120, y2, 3), (x1, y2, r)]), y1, y2)
    i.key(rect(122, 44, 134, 230, 6))
    i.key(circle(128, 38, 13), 25, 51)
    i.band(122, 56, 12, 5)


def strata(i):
    """The history in layers, newest on top, with the caret that pastes it."""
    i.glow(104, 160)
    i.cool(rect(86, 46, 206, 116, 18))
    i.rows([(150, 62, 40, 8)])
    i.cool(rect(70, 86, 190, 158, 18))
    i.rows([(140, 102, 36, 8), (140, 122, 24, 8)])
    i.warm(rect(54, 128, 174, 210, 18), 128, 210)
    i.key(poly([(178, 116, 4), (218, 116, 4), (218, 128, 4), (204, 128, 1), (204, 210, 1), (218, 210, 4),
                (218, 222, 4), (178, 222, 4), (178, 210, 4), (192, 210, 1), (192, 128, 1), (178, 128, 4)]), 116, 222)


def holdfast(i):
    """A paper clip that never lets go of two pages."""
    i.glow()
    i.cool(poly([(134, 70, 4), (198, 70, 20), (198, 212, 20), (134, 212, 4)]))
    i.rows([(160, 118, 26, 9), (160, 146, 26, 9), (160, 174, 16, 9)])
    i.warm(poly([(58, 70, 20), (122, 70, 4), (122, 212, 4), (58, 212, 20)]), 70, 212)
    i.key_line("M114 168 L114 54 A16 16 0 0 1 146 54 L146 150 A11 11 0 0 1 124 150 L124 80 A5 5 0 0 1 134 80 L134 134",
               11, 36, 172)


def folio(i):
    """An open book of everything copied, with its ribbon."""
    i.glow(100, 140)
    i.cool(poly([(134, 60, 4), (200, 72, 18), (200, 214, 18), (134, 204, 4)]))
    i.rows([(146, 98, 22, 8), (146, 122, 40, 8), (146, 146, 40, 8), (146, 170, 30, 8)])
    i.warm(poly([(56, 72, 18), (122, 60, 4), (122, 204, 4), (56, 214, 18)]), 60, 214)
    i.key(poly([(170, 34, 3), (186, 34, 3), (186, 232, 1), (178, 222, 1), (170, 232, 1)]), 34, 232)


def relay(i):
    """What's copied in one place, carried to the next."""
    i.glow(98, 96)
    i.cool(rect(110, 116, 206, 212, 18))
    i.rows([(126, 162, 64, 9), (126, 184, 44, 9)])
    i.warm(rect(50, 44, 146, 140, 18), 44, 140)
    i.key_line("M164 70 C190 70 194 84 194 98", 12, 64, 120)
    i.key(poly([(180, 98, 2), (208, 98, 2), (194, 118, 3)]), 64, 120)
    i.key_line("M92 166 C66 166 62 152 62 138", 12, 132, 172)
    i.key(poly([(48, 140, 2), (76, 140, 2), (62, 120, 3)]), 120, 172)


def copyward(i):
    """A shield split by a key: a guard for what you copy."""
    i.glow(100, 128)
    i.cool(poly([(138, 54, 3), (196, 54, 18), (196, 160, 44), (138, 220, 4)]))
    i.rows([(150, 86, 32, 9), (150, 112, 32, 9), (150, 138, 22, 9)])
    i.warm(poly([(60, 54, 18), (118, 54, 3), (118, 220, 4), (60, 160, 44)]), 54, 220)
    i.key(rect(123, 64, 133, 214, 4) + " " + rect(130, 176, 144, 186, 2) + " " + rect(130, 194, 140, 204, 2), 64, 214)
    i.key(circle(128, 46, 21) + " " + circle(128, 46, 8), 25, 67, 'fill-rule="evenodd"')


def keepsake(i):
    """A padlock that holds what you copied: kept, and kept closed."""
    i.glow(104, 160)
    i.key_line("M94 118 L94 88 A34 34 0 0 1 162 88 L162 118", 15, 50, 120, "butt")
    i.cool(poly([(138, 104, 4), (198, 104, 22), (198, 214, 22), (138, 214, 4)]))
    i.rows([(150, 132, 34, 9), (150, 158, 34, 9), (150, 184, 22, 9)])
    i.warm(poly([(58, 104, 22), (118, 104, 4), (118, 214, 4), (58, 214, 22)]), 104, 214)
    i.key(rect(121, 96, 135, 226, 7))
    i.band(121, 112, 14, 5)


CONCEPTS = [
    ("Clasp", "Holds what you copy, and locks it.", clasp),
    ("Sheaf", "Everything you copy, kept together.", sheaf),
    ("Cairn", "Your copies, stacked where you left them.", cairn),
    ("Strata", "Your history in layers, newest on top.", strata),
    ("Holdfast", "Never lets go of what you copied.", holdfast),
    ("Folio", "A private book of everything you copy.", folio),
    ("Relay", "Carries what you copy from app to app.", relay),
    ("Copyward", "A guard for everything you copy.", copyward),
    ("Keepsake", "Keeps what you copy, under lock.", keepsake),
]


def icon(draw, light, size, uid):
    i = Icon(light, uid)
    draw(i)
    return i.svg(size)


def browser():
    for base in (os.environ.get("ProgramFiles(x86)", ""), os.environ.get("ProgramFiles", ""),
                 os.environ.get("LOCALAPPDATA", "")):
        for exe in (r"Microsoft\Edge\Application\msedge.exe", r"Google\Chrome\Application\chrome.exe"):
            if base and os.path.exists(os.path.join(base, exe)):
                return os.path.join(base, exe)
    sys.exit("Microsoft Edge or Chrome is needed to render the icons")


def sheet(light):
    bg, panel, line, text, text2, text3 = (("#eeeef1", "#f6f6f8", "#e0e0e5", "#1d1d22", "#5a5a64", "#85858f") if light
                                           else ("#151517", "#1a1a1d", "#26262a", "#e6e6ea", "#a0a0aa", "#74747e"))
    cards = ""
    for n, (name, line_, draw) in enumerate(CONCEPTS, 1):
        uid = f"{'l' if light else 'd'}{n}_"
        big = icon(draw, light, 176, uid + "a")
        other = icon(draw, not light, 64, uid + "b")
        small = "".join(icon(draw, light, s, uid + f"s{s}") for s in (48, 32, 24, 16))
        cards += (f'<div class="card"><div class="num">{n}</div><div class="big">{big}</div>'
                  f'<div class="name">{name}</div><div class="line">{line_}</div>'
                  f'<div class="sizes">{other}<span class="sep"></span>{small}</div></div>')
    css = f"""
@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-Regular.ttf'); font-weight: 400; }}
@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-SemiBold.ttf'); font-weight: 600; }}
body {{ margin: 0; background: {bg}; font-family: Tessel, 'Segoe UI', sans-serif; color: {text}; }}
.page {{ padding: 40px 48px 48px; width: 1344px; }}
h1 {{ font-size: 30px; font-weight: 600; margin: 0 0 6px; letter-spacing: -.2px; }}
.sub {{ font-size: 15px; color: {text2}; margin: 0 0 32px; }}
.grid {{ display: grid; grid-template-columns: repeat(3, 1fr); gap: 16px; }}
.card {{ position: relative; background: {panel}; border: 1px solid {line}; border-radius: 12px; padding: 28px 24px 22px;
        display: flex; flex-direction: column; align-items: center; }}
.num {{ position: absolute; left: 18px; top: 14px; font-size: 13px; color: {text3}; font-weight: 600; }}
.big {{ line-height: 0; margin-bottom: 14px; }}
.name {{ font-size: 24px; font-weight: 600; }}
.line {{ font-size: 13px; color: {text2}; margin: 4px 0 18px; }}
.sizes {{ display: flex; align-items: flex-end; gap: 14px; line-height: 0; }}
.sep {{ width: 1px; height: 40px; background: {line}; }}
"""
    return (f"<!doctype html><meta charset=utf-8><style>{css}</style><div class=page>"
            f"<h1>Nine names for EG Clipboard</h1><p class=sub>Each with its icon in the family's style, beside Freepad "
            f"and EG Player: large, on {'the dark' if light else 'the orange'} tile for Windows' other mode, and at "
            f"48, 32, 24 and 16 pixels.</p><div class=grid>{cards}</div></div>")


def render(html, path, height):
    path = Path(path)
    path.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        page = Path(tmp, "sheet.html")
        page.write_text(html, encoding="utf-8")
        subprocess.run([browser(), "--headless=new", "--disable-gpu", "--no-first-run", "--hide-scrollbars",
                        f"--user-data-dir={Path(tmp, 'profile')}", "--force-device-scale-factor=1",
                        "--allow-file-access-from-files", f"--window-size=1440,{height}", f"--screenshot={path}",
                        page.as_uri()], check=True, timeout=120, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        # Edge's starter can return before the page is drawn: the page stays until the picture is there
        for _ in range(600):
            if path.exists() and path.stat().st_size > 0:
                time.sleep(.5)
                break
            time.sleep(.1)
        else:
            sys.exit(f"{path} wasn't drawn")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, _, draw in CONCEPTS:
        (OUT / f"{name.lower()}.svg").write_text(icon(draw, False, 512, "e"), encoding="utf-8")
        (OUT / f"{name.lower()}-light.svg").write_text(icon(draw, True, 512, "e"), encoding="utf-8")
    for light in (False, True):
        render(sheet(light), OUT / f"sheet-{'light' if light else 'dark'}.png", 1330)
        print("wrote", OUT / f"sheet-{'light' if light else 'dark'}.png")


if __name__ == "__main__":
    main()

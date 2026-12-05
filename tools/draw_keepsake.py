"""Keepsake: other icons to choose from. The first one split the tile like Freepad's (an orange half, a white bar, a grey
half with rows); these keep the family's materials (the dark glass tile, the orange, the grey and the white parts, and
their bevels) but take shapes of their own.

    python tools/draw_keepsake.py      writes preview/names-and-icons/keepsake-sheet-dark.png and -light.png, and
                                       each icon as keepsake-<name>.svg and keepsake-<name>-light.svg
"""
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from draw_concepts import FONTS, OUT, Icon, circle, f, keepsake, poly, rect, render  # noqa: E402

FREEPAD = Path(__file__).resolve().parents[2] / "EG-Notepad" / "assets"


class Parts(Icon):
    """The family's parts, with a grey line and parts turned as a whole."""

    def cool_line(self, d, width, cap="round", y1=40, y2=140):
        if self.light:
            self.body += (f'<path d="{d}" fill="none" stroke="#fff" stroke-opacity=".5" stroke-width="{width}" '
                          f'stroke-linecap="{cap}"/>')
        else:
            paint = self.linear([(0, "#9a9aa5"), (1, "#5a5a64")], 128, y1, 128, y2)
            self.body += (f'<path d="{d}" fill="none" stroke="{paint}" stroke-width="{width}" stroke-linecap="{cap}" '
                          f'filter="{self.bevel("#000", .35, .45, .45)}"/>')

    def key_line_t(self, d, width, y1, y2, extra):
        paint, flt = self._key_paint(y1, y2)
        self.body += (f'<path d="{d}" fill="none" stroke="{paint}" stroke-width="{width}" stroke-linecap="round" '
                      f'stroke-linejoin="round" filter="{flt}" {extra}/>')

    def accent(self, d, extra=""):  # a small flat orange mark, like the pen's band on Freepad's
        self.body += f'<path d="{d}" fill="{"#ff9a5c" if self.light else "#ff7a3d"}" {extra}/>'

    def ink(self, d, op=1.0, extra=""):  # a mark in the colour of the rows
        color, base = ("#b22c08", .55) if self.light else ("#2a2a2f", .75)
        self.body += f'<path d="{d}" fill="{color}" opacity="{base * op:.2f}" {extra}/>'


def flower(cx, cy, r_out, r_in, points, r=3.0):
    pts = []
    for k in range(points * 2):
        a = math.pi * k / points - math.pi / 2
        rr = r_out if k % 2 == 0 else r_in
        pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a), r))
    return poly(pts)


# ---- the alternates

def locket(i):
    """A locket on its ring: what you copied, kept close and closed."""
    i.glow(128, 150)
    i.key_line(circle(128, 50, 14), 9, 30, 70)
    i.key(rect(122, 60, 134, 80, 4), 60, 80)
    i.warm(circle(128, 144, 70), 74, 214)
    i.cool(circle(128, 144, 44))
    i.rows([(106, 124, 44, 9), (106, 146, 44, 9), (106, 168, 26, 9)])


def treasure(i):
    """A keepsake box, open, with what was kept standing in it."""
    i.glow(128, 150)
    i.cool(rect(118, 62, 182, 136, 8), 'transform="rotate(11 150 99)"')
    i.key(rect(74, 58, 144, 136, 8), 58, 136, 'transform="rotate(-8 109 97)"')
    i.rows([(88, 76, 40, 8), (88, 94, 40, 8), (88, 112, 26, 8)], 'transform="rotate(-8 109 97)"')
    i.warm(rect(54, 132, 202, 212, 20), 132, 212)
    i.cool(rect(46, 120, 210, 144, 12))
    i.key(rect(116, 132, 140, 160, 6), 132, 160)
    i.ink(circle(128, 144, 3.5))


def letter(i):
    """A letter under a wax seal: kept, and only for you."""
    i.glow(128, 140)
    i.cool(rect(42, 70, 214, 194, 18))
    i.rows([(60, 164, 36, 8), (60, 178, 22, 8)])
    i.warm(poly([(42, 70, 18), (214, 70, 18), (128, 146, 14)]), 70, 146)
    i.key(flower(128, 148, 29, 25, 12), 119, 177)
    i.accent(circle(128, 148, 12))


def padlock(i):
    """A padlock whose top is a clipboard's clip, holding lines of text."""
    i.glow(128, 166)
    i.cool_line("M88 124 L88 94 A40 40 0 0 1 168 94 L168 124", 18, "butt", 50, 124)
    i.warm(rect(54, 114, 202, 218, 26), 114, 218)
    i.key(rect(102, 100, 154, 128, 10) + " " + rect(116, 108, 140, 118, 5), 100, 128, 'fill-rule="evenodd"')
    i.rows([(80, 150, 96, 10), (80, 172, 96, 10), (80, 194, 54, 10)])


def snapshot(i):
    """A snapshot kept: a picture in its white frame, on top of what came before."""
    i.glow(110, 150)
    t2 = 'transform="rotate(12 156 110)"'
    i.cool(rect(110, 52, 202, 168, 10), t2)
    i.rows([(124, 140, 50, 8)], t2)
    t = 'transform="rotate(-8 106 140)"'
    i.key(rect(50, 66, 162, 214, 10), 66, 214, t)
    i.warm(rect(62, 78, 150, 166, 6), 78, 166, t)
    i.ink("M62 166 L62 150 L92 120 L112 140 L124 128 L150 154 L150 166 Z", .9, t)
    i.key(circle(130, 100, 9), 91, 109, t)  # the sun
    i.rows([(68, 182, 52, 9)], t)


def tag(i):
    """A tag on its string: a name for what you keep."""
    i.glow(128, 140)
    t = 'transform="rotate(-20 128 132)"'
    shape = poly([(46, 132, 8), (84, 92, 12), (210, 92, 22), (210, 172, 22), (84, 172, 12)])
    i.warm(shape + " " + circle(82, 132, 11), 92, 172, 'fill-rule="evenodd" ' + t)
    i.rows([(110, 114, 76, 10), (110, 136, 76, 10), (110, 158, 46, 10)], t)
    i.key_line_t("M82 132 C58 132 40 112 44 84", 8, 80, 136, t)


ALTERNATES = [
    ("Locket", "Kept close, and closed.", locket),
    ("Keepsake box", "What you keep, standing in its box.", treasure),
    ("Sealed letter", "Kept, and for you alone.", letter),
    ("Clip lock", "A padlock with a clipboard's clip.", padlock),
    ("Snapshot", "Every copy kept, like a photo.", snapshot),
    ("Tag", "A name for what you keep.", tag),
]


def make(draw, light, size, uid):
    i = Parts(light, uid)
    draw(i)
    return i.svg(size)


def sheet(light):
    bg, panel, line, text, text2, text3 = (("#eeeef1", "#f6f6f8", "#e0e0e5", "#1d1d22", "#5a5a64", "#85858f") if light
                                           else ("#151517", "#1a1a1d", "#26262a", "#e6e6ea", "#a0a0aa", "#74747e"))
    cards = ""
    for n, (name, line_, draw) in enumerate(ALTERNATES):
        uid = f"{'l' if light else 'd'}{n}_"
        big = make(draw, light, 176, uid + "a")
        other = make(draw, not light, 64, uid + "b")
        small = "".join(make(draw, light, s, uid + f"s{s}") for s in (48, 32, 24, 16))
        cards += (f'<div class="card"><div class="num">{"ABCDEF"[n]}</div><div class="big">{big}</div>'
                  f'<div class="name">{name}</div><div class="line">{line_}</div>'
                  f'<div class="sizes">{other}<span class="sep"></span>{small}</div></div>')
    fp = (FREEPAD / ("freepad-light.png" if light else "freepad.png")).as_uri()
    old = make(keepsake, light, 64, "old")
    css = f"""
@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-Regular.ttf'); font-weight: 400; }}
@font-face {{ font-family: Tessel; src: url('{FONTS}/EGTessel-SemiBold.ttf'); font-weight: 600; }}
body {{ margin: 0; background: {bg}; font-family: Tessel, 'Segoe UI', sans-serif; color: {text}; }}
.page {{ padding: 40px 48px 48px; width: 1344px; }}
.head {{ display: flex; align-items: flex-end; justify-content: space-between; margin-bottom: 28px; }}
h1 {{ font-size: 30px; font-weight: 600; margin: 0 0 6px; letter-spacing: -.2px; }}
.sub {{ font-size: 15px; color: {text2}; margin: 0; max-width: 760px; }}
.ref {{ display: flex; gap: 20px; align-items: center; background: {panel}; border: 1px solid {line}; border-radius: 12px;
        padding: 12px 18px; }}
.ref div {{ display: flex; flex-direction: column; align-items: center; gap: 6px; font-size: 12px; color: {text3}; line-height: 1; }}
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
    return (f"<!doctype html><meta charset=utf-8><style>{css}</style><div class=page><div class=head><div>"
            f"<h1>Keepsake: six other icons</h1><p class=sub>The first one split the tile the way Freepad's does. "
            f"These keep the family's glass, orange, grey and white, in shapes of their own. Large, on "
            f"{'the dark' if light else 'the orange'} tile for Windows' other mode, and at 48, 32, 24 and 16 pixels."
            f"</p></div><div class=ref><div><img src='{fp}' width=64 height=64>Freepad</div>"
            f"<div>{old}First Keepsake</div></div></div><div class=grid>{cards}</div></div>")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, _, draw in ALTERNATES:
        slug = name.lower().replace(" ", "-")
        (OUT / f"keepsake-{slug}.svg").write_text(make(draw, False, 512, "e"), encoding="utf-8")
        (OUT / f"keepsake-{slug}-light.svg").write_text(make(draw, True, 512, "e"), encoding="utf-8")
    for light in (False, True):
        path = OUT / f"keepsake-sheet-{'light' if light else 'dark'}.png"
        render(sheet(light), path, 1000)
        print("wrote", path)


if __name__ == "__main__":
    main()

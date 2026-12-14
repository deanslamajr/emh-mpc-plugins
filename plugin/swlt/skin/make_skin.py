#!/usr/bin/env python3
"""Super Wavetable LFO Turbo: writes the skin's layout and artwork from one place (skin version 2).

    python3 plugin/swlt/skin/make_skin.py

Writes, from the coordinates below:
  plugin/swlt/layout.conf        the kit's layout (tabs LFO with five sub-pages, TRIG with two, DEST with the sub-pages
                                 Route and Dest 1 to 4, each Dest with four views, MASTER (0.5.9), SETUP)
  plugin/swlt/skin/art/*.svg     page backgrounds, mode overlays, button and toggle pictures
  plugin/swlt/skin/art/lcol.png    the LFO window's column strip (a dash at each of 39 heights)
  plugin/swlt/skin/art/l*.png      the LFO window's playhead, its value meter and the Reset flash
The build (plugin/swlt/build.sh) only reads these files. Run this script after a change here and commit what it writes.

The design: the tile layout of the owner's mockups "S Black box" / "U Tube" on the LFO page, the rows of "N Drawer
Turbo" on ROUTING and SETUP, and the colours and type of "Q Marquee Day" on all three. The kit's skin rules that apply
(kit docs/SKIN_STUDIO.md, the device tests of the new skin):
  - Layout coordinates are Force Shadow coordinates: the plugin area is y 86 .. 714. This script works in screen
    coordinates (y 0 .. 628) and adds Y0 for the layout.
  - "art": "html" in vst.json: the browser renderer draws the pictures. MPC draws the live text (names, values) in
    Titillium Web; only baked text can use Chakra Petch. A live text size (tsize=, vs=) is MPC's font height, about
    1.52 x the CSS font size (kit docs/COMMUNITY_SKINS.md).
  - A number field under when= is buttons plus a readout (a stepper under when= loses its arrows).
  - The LFO window and the destination windows are 64 display-only filmstrips (meters), one per column, which the
    engine computes (lw_NN, dN_tNN). MPC keeps every filmstrip in RAM until a reboot, so no picture per table.

Needs Python 3 with Pillow.
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
PLUG = os.path.dirname(HERE)                      # plugin/swlt
ROOT = os.path.dirname(os.path.dirname(PLUG))     # the repository
ART = os.path.join(HERE, "art")
REL = "skin/art"                                  # art paths in layout.conf (relative to plugin/swlt)
Y0 = 86                                           # screen y 0 = layout y 86

# palette ("Q Marquee Day")
CREAM, INK, RED, RED_DK, BLUE, YELLOW, WHITE = "#F3EBDD", "#15171C", "#E5262B", "#B3131A", "#1D3FB0", "#FFC61A", "#FDFDFD"
CAP, WIN, LAMP = "#D8281F", "#0C0E14", "#D9CDB8"
GREY_BG, GREY_LN, GREY_TX = "#E9E5DD", "#B9B4AA", "#9E998F"     # a control that does nothing now (Scan off)
FONT = 'font-family="Chakra Petch" font-style="italic" font-weight="700"'

# the destination colours ("ELECTRIC WINE", variant D, the owner's pick of 2026-12-06): a fill for each of D1 to D4 and
# the colour of text on that fill. RED stays the colour of ON and YELLOW the colour of live data.
PEACH, SURF, WINE, LIME = "#FFAA7A", "#00EFEF", "#7A0026", "#8EE000"
DEST_FILL = (PEACH, SURF, WINE, LIME)                 # index 0 = D1
DEST_TEXT = (INK, INK, WHITE, INK)
RING = 3                                              # the white ring of the WINE row's keys on Route


def mix(fill, base, a):
    """fill x a + base x (1 - a), per channel, rounded."""
    h = lambda c: [int(c[i:i + 2], 16) for i in (1, 3, 5)]
    return "#" + "".join("%02X" % round(p * a + q * (1 - a)) for p, q in zip(h(fill), h(base)))


DEST_TINT = tuple(mix(c, WHITE, 0.3) for c in DEST_FILL)   # the 30% tint of the Route rows
assert DEST_TINT == ("#FEE4D6", "#B1F9F9", "#D6B1BC", "#DCF4B1"), DEST_TINT



def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def text(x, y, s, size, fill=INK, anchor="start", spacing=0, italic=True, extra=""):
    st = FONT if italic else 'font-family="Chakra Petch" font-weight="700"'
    sp = ' letter-spacing="%g"' % spacing if spacing else ""
    return '<text x="%g" y="%g" font-size="%g" fill="%s" text-anchor="%s"%s %s%s>%s</text>' % (
        x, y, size, fill, anchor, sp, st, extra, esc(s))


def svg(w, h, body):
    return '<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">%s</svg>\n' % (w, h, w, h, body)


def write(name, content):
    os.makedirs(ART, exist_ok=True)
    with open(os.path.join(ART, name), "w") as f:
        f.write(content)
    return "%s/%s" % (REL, name)


# ---------------------------------------------------------------- pictures of controls

def qbutton(w, h, fill=WHITE, pressed=False, r=10, shadow=4, body="", ring=0):
    """A "Marquee Day" button: a rounded box with a 4 px ink border and a hard ink shadow down-right.
    Pressed: the box moves onto its shadow. ring > 0: a white ring of that width outside the ink border (the box
    shrinks by ring on each side, so the picture keeps its size)."""
    bw, bh = w - shadow - 4, h - shadow - 4
    dx = shadow if pressed else 0
    o = ""
    if not pressed:
        o += '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s"/>' % (2 + shadow, 2 + shadow, bw, bh, r, INK)
    if ring:
        o += '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" stroke="%s" stroke-width="4"/>' % (
            2 + dx, 2 + dx, bw, bh, r, WHITE, WHITE)
    o += '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" stroke="%s" stroke-width="4"/>' % (
        2 + dx + ring, 2 + dx + ring, bw - 2 * ring, bh - 2 * ring, max(0, r - ring), fill, INK)
    return o + ('<g transform="translate(%g %g)">%s</g>' % (dx, dx, body) if body else "")


def button_pics(w, h):
    """Off and on (pressed) pictures of a step button or an option segment of w x h; the renderer writes the label."""
    off = write("btn_%dx%d.svg" % (w, h), svg(w, h, qbutton(w, h)))
    on = write("btn_%dx%d_on.svg" % (w, h), svg(w, h, qbutton(w, h, BLUE, pressed=True)))
    return off, on


def seg_pics(w, h):
    """Option segment: white, or blue when selected (Q's .b and .b.sel), no shadow when selected."""
    off = write("seg_%dx%d.svg" % (w, h), svg(w, h, qbutton(w, h, shadow=3)))
    on = write("seg_%dx%d_on.svg" % (w, h), svg(w, h, qbutton(w, h, BLUE, pressed=True, shadow=3)))
    return off, on


# A Scan control while Scan is off (0.4.7, the owner's S2.2 item 10a): a picture, not an input. Until 0.4.6 the grey
# copies were the same option keys and slider in grey, and they still took taps. Now each is a display-only meter (a
# film strip with no actions, bound to the parameter: a tap does nothing) whose frame i is the row of grey keys with
# option i selected, drawn as the kit drew the grey keys (qbutton in grey, the label at the centre of the box, ink on
# an unselected key and white on the selected one, skin.css .seg-tx). The engine ignores a host set of these
# parameters while Scan is off (engine.c scan_locked), so a Q-Link turn cannot move them either.
def grey_seg_box(w, h, pressed):
    return qbutton(w, h, GREY_TX if pressed else GREY_BG, pressed=pressed, shadow=3).replace(INK, GREY_LN)


def grey_seg_strip(name, options, w, h, gap=2):
    """-> (the strip, its frame width). The kit reads a strip as frames side by side when it is wider than high
    (skin_assets.strip_layout), so a strip of few wide frames (Mode, Shape: 2 of 202 x 88) goes across."""
    rw, n = len(options) * w + (len(options) - 1) * gap, len(options)
    across = n * h < rw
    o = ""
    for i in range(len(options)):
        f = ""
        for j, lab in enumerate(options):
            x, on = j * (w + gap), i == j
            d = 1.5 if on else -1.5                      # the label moves with its box (skin.css)
            f += '<g transform="translate(%d 0)">%s</g>' % (x, grey_seg_box(w, h, on))
            f += ('<text x="%g" y="%g" font-size="18" fill="%s" text-anchor="middle" dominant-baseline="central" '
                  'letter-spacing="0.36" %s style="font-weight:700">%s</text>') % (x + w / 2 + d, h / 2 + d, WHITE if on else INK, FONT, esc(lab))
        o += '<svg x="%d" y="%d" width="%d" height="%d" overflow="hidden">%s</svg>' % (
            i * rw if across else 0, 0 if across else i * h, rw, h, f)
    return write("grey_%s.svg" % name, svg(rw * n, h, o) if across else svg(rw, h * n, o)), rw


GREY_RANGE_FR = 101           # one frame per % of Scan Range (0 .. 100)


def grey_range_strip(w=164, h=44, frames=GREY_RANGE_FR):
    """The grey Range slider as the kit drew it with img=/base= (html_art.py slider_frame): the track stretched over
    w x h, the 44 x 44 thumb at x = t (w - 44)."""
    o = ""
    for k in range(frames):
        tx = round(k / (frames - 1) * (w - 44))
        f = '<rect x="2" y="6" width="%d" height="32" rx="16" fill="%s" stroke="%s" stroke-width="3"/>' % (w - 4, GREY_BG, GREY_LN)
        f += '<circle cx="%d" cy="22" r="18" fill="%s" stroke="%s" stroke-width="4"/>' % (tx + 22, GREY_BG, GREY_LN)
        o += '<svg x="0" y="%d" width="%d" height="%d" overflow="hidden">%s</svg>' % (k * h, w, h, f)
    return write("grey_scan_range.svg", svg(w, h * frames, o))


# 0.4.7 (the owner, S2.2 item 9): a fader whose 0 is at its middle (Depth and Position, -100 .. 100 %) shows that point:
# an ink mark across the well at the middle, and the red fill from the middle to the thumb (a plain fader fills from the
# bottom). The kit has no option for it, so the fader takes a ready strip (strip=): the kit's own fader (html_art.py
# slider_parts: the well, a 6 px fill, a thumb of w - 8 at 4 px from the ends, the colours of skin.css) drawn here frame
# by frame. FADER_FRAMES = the kit's strip_frames(444): 12288 // 444 = 27 frames, frame k at the value k / 26.
FADER_FRAMES = 27


def bipolar_fader(w=64, h=444, frames=FADER_FRAMES):
    pad, th = 4, w - 8
    mid = pad + round(0.5 * (h - 2 * pad - th)) + th // 2              # the thumb's centre at the value 0 (= h / 2)
    o = ""
    for k in range(frames):
        t = k / (frames - 1)
        ty = pad + round((1 - t) * (h - 2 * pad - th))
        c = ty + th // 2
        top = k * h
        f = '<rect x="0" y="0" width="%d" height="%d" rx="%g" fill="#E4D8C3" stroke="%s" stroke-width="2.5"/>' % (w, h, w / 2, INK)
        f += '<rect x="%g" y="%d" width="6" height="%d" rx="3" fill="%s"/>' % (w / 2 - 3, min(c, mid), abs(c - mid), RED)
        f += '<rect x="9" y="%g" width="%d" height="3" rx="1.5" fill="%s"/>' % (mid - 1.5, w - 18, INK)   # the zero mark
        f += '<circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="3.5"/>' % (w / 2, ty + th / 2, th / 2, YELLOW, INK)
        o += '<svg x="0" y="%d" width="%d" height="%d" overflow="hidden">%s</svg>' % (top, w, h, f)
    return write("fader_bi_%dx%d.svg" % (w, h), svg(w, h * frames, o))


def pill_pics(name, w, h, size):
    """An On/Off switch (N's pill) in the palette: on is red with the knob right, off is white with the knob left."""
    def pic(on):
        r = (h - 4) / 2
        k = r - 5
        cx = w - 2 - r if on else 2 + r
        o = '<rect x="2" y="2" width="%g" height="%g" rx="%g" fill="%s" stroke="%s" stroke-width="3.5"/>' % (
            w - 4, h - 4, r, RED if on else WHITE, INK)
        o += '<circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="3"/>' % (cx, h / 2, k, WHITE if on else INK, INK)
        free = (2, w - 2 - 2 * r) if on else (2 + 2 * r, w - 2)       # the part of the pill the knob leaves free
        o += text((free[0] + free[1]) / 2, h / 2 + size * 0.36, "ON" if on else "OFF", size, WHITE if on else INK, "middle", 1)
        return svg(w, h, o)
    return write("%s_off.svg" % name, pic(False)), write("%s_on.svg" % name, pic(True))


def tap_tile(name, w, h, cap, states, fills, inks, pressed_on=False):
    """A tile that is one big button (S's SYNC / RESET / Output tiles): caption, word, hint, in Q's button style."""
    pics = []
    for i, (word, hint) in enumerate(states):
        body = text(18, 34, cap, 18, inks[i], spacing=1.5)
        body += text(18, h * 0.55 + 10, word, 46, inks[i])
        if hint:
            body += text(18, h - 28, hint, 17, inks[i])
        pics.append(svg(w, h, qbutton(w, h, fills[i], pressed=pressed_on and i == 1, r=12, shadow=5, body=body)))
    return write("%s_off.svg" % name, pics[0]), write("%s_on.svg" % name, pics[1])


# ---------------------------------------------------------------- page parts

def panel(x, y, w, h, fill="none", stroke=BLUE, sw=3, r=12):
    return '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" stroke="%s" stroke-width="%g"/>' % (
        x + sw / 2, y + sw / 2, w - sw, h - sw, r, fill, stroke, sw)


def window(x, y, w, h):
    """Q's dark display window: a 4 px white border."""
    return panel(x, y, w, h, WIN, WHITE, 4, 12)


def stripes(x, y, w, h, bar=22, gap=16, fade=True, colour=RED):
    """Q's skewed red stripes (or colour), fading out to the right."""
    o = ""
    n = int(w // (bar + gap)) + 1
    for i in range(n):
        bx = x + i * (bar + gap)
        if bx >= x + w:
            break
        op = 1 - i / n if fade else 1
        o += '<rect x="%g" y="%g" width="%g" height="%g" fill="%s" opacity="%.2f" transform="skewX(-10)" transform-origin="%g %g"/>' % (
            bx, y, min(bar, x + w - bx), h, colour, op, bx, y + h)
    return o


# The logo's ink box at size 22 (the browser renderer, measured on the 0.4.6 Route render: text 911 .. 1140, the TURBO
# plate and its shadow to 1235, y 19 .. 48 for logo(910, 40, 22)): left, top, width, height from (x, y)
LOGO22 = (1, -21, 325, 30)


def logo_centred(cx, cy, size=22):
    """logo() with its ink box (LOGO22, scaled) centred on cx, cy (the owner, S2.2 items 1 and 8)."""
    k = size / 22.0
    l, t, w, h = (v * k for v in LOGO22)
    return logo(cx - w / 2 - l, cy - h / 2 - t, size)


def logo(x, y, size=40, emh=True):
    """SUPER WAVETABLE LFO [TURBO]: red with a blue offset copy (Q's drop shadow), and the red TURBO plate."""
    gid = "swlt-red-%d" % size
    o = '<defs><linearGradient id="%s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="%s"/>' \
        '<stop offset="1" stop-color="%s"/></linearGradient></defs>' % (gid, RED, RED_DK)
    word = "SUPER WAVETABLE LFO"
    sh = max(1.5, size / 13)
    o += text(x + sh, y + sh, word, size, BLUE)
    o += text(x, y, word, size, "url(#%s)" % gid)
    tw = size * 10.45           # width of the words in Chakra Petch Bold Italic (measured in the preview)
    px, ph, pw = x + tw + size * 0.4, size * 1.15, size * 3.6
    py = y - size * 0.92
    plate = '<g transform="skewX(-10)" transform-origin="%g %g">' % (px, py + ph)
    plate += '<rect x="%g" y="%g" width="%g" height="%g" fill="%s"/>' % (px + sh + 2, py + sh + 2, pw, ph, INK)
    plate += '<rect x="%g" y="%g" width="%g" height="%g" fill="%s"/></g>' % (px, py, pw, ph, RED)
    o += plate + text(px + pw / 2 - 2, y - 1, "TURBO", size * 0.95, WHITE, "middle")
    return o, px + pw + 10


def header(title, sub):
    """ROUTING and SETUP: the page name, the stripes and the small logo; a 3 px ink rule under it."""
    o = text(20, 40, title, 32, INK, spacing=1)
    tw = len(title) * 21 + 26
    o += stripes(20 + tw, 18, 64, 24, bar=7, gap=6, fade=False)
    if sub:
        o += text(20 + tw + 84, 38, sub, 18, INK, spacing=2.5, italic=False)
    lg, _ = logo_centred(910 + LOGO22[2] / 2, 27)     # its ink centred in the band y 0 .. 54 (the owner, S2.2 item 8)
    o += lg
    o += '<rect x="12" y="54" width="1256" height="3" fill="%s"/>' % INK
    return o


def page(body):
    return svg(1280, 628, '<rect width="1280" height="628" fill="%s"/>' % CREAM + body)


# ---------------------------------------------------------------- the LFO page window

LCOLH, LSTEP = 288, 7          # the LFO window's column: 288 px high (40 frames: 11520 px, under MPC's 12288), 7 px a step


def line_strip():
    """The LFO window's column strip: frame 0 empty, frame n a yellow dash of 12 x 6 px, n - 1 steps of 7 px up from the
    bottom. 64 columns side by side draw the wave as a stepped line (engine.c: the raw shape, -1 .. 1 to frames 1 .. 39)."""
    from PIL import Image, ImageDraw
    im = Image.new("RGBA", (COLW, LCOLH * TFRAMES), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for n in range(1, TFRAMES):
        yc = n * LCOLH + line_y(n)
        d.rectangle([0, yc - 3, COLW - 1, yc + 2], fill=YELLOW)
    im.save(os.path.join(ART, "lcol.png"), optimize=True)
    return "%s/lcol.png" % REL


def line_y(n):
    """The middle of frame n's dash, from the top of the column."""
    return LCOLH - 8 - (n - 1) * LSTEP


# The playhead and the value meter (0.4): each a filmstrip of its own over the line's 288 px column.
POS_W = 14


def strip_png(name, w, h, frames, draw):
    """A vertical filmstrip: frame n is drawn by draw(d, n, top) on a clear ground (frame 0 stays empty)."""
    from PIL import Image, ImageDraw
    im = Image.new("RGBA", (w, h * frames), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for n in range(1, frames):
        draw(d, n, n * h)
    im.save(os.path.join(ART, name), optimize=True)
    return "%s/%s" % (REL, name)


def rgba(hexc, a):
    return tuple(int(hexc[i:i + 2], 16) for i in (1, 3, 5)) + (a,)


def head_strip():
    """lp_NN, the playhead: frame n is a pale bar over the full column and a white dash over the line's dash of frame n
    (the owner's pick of the 0.4 demo: the Bright and Bar looks together)."""
    def draw(d, n, top):
        d.rectangle([0, top, COLW - 1, top + LCOLH - 1], fill=rgba(WHITE, 84))
        yc = top + line_y(n)
        d.rectangle([0, yc - 4, COLW - 1, yc + 3], fill=WHITE)
    return strip_png("lhead.png", COLW, LCOLH, TFRAMES, draw)


# Text readouts as pictures (0.4): each character of a VALUE text or of CYCLE is a meter whose frame is a glyph. A polled
# text readout made MPC rebuild the page on screen at each change (device test, 0.4.0). GLYPHS must match engine.c.
GLYPHS = " 0123456789./!-:?abcdefghijklmnopqrstuvwxyzBNPR"
NCELL_V, NCELL_C = 10, 16


def titillium():
    """MPC's own text font (the kit's copy), so the cells look like MPC's readouts."""
    for d in (os.path.join(os.path.dirname(ROOT), "mpc-vst-plugins"), os.path.join(ROOT, "build", "kit")):
        f = os.path.join(d, "tools", "html_art", "fonts", "TitilliumWeb-Bold.ttf")
        if os.path.exists(f):
            return f
    raise SystemExit("TitilliumWeb-Bold.ttf not found: the porting kit next to this repository, or build/kit")


def glyph_strip(name, cw, ch, size, colour=WHITE):
    """A cell's filmstrip: frame i is GLYPHS[i] in Titillium Web Bold, centred, squeezed into cw when wider."""
    from PIL import Image, ImageDraw, ImageFont
    font = ImageFont.truetype(titillium(), size)
    im = Image.new("RGBA", (cw, ch * len(GLYPHS)), (0, 0, 0, 0))
    asc, desc = font.getmetrics()
    for i, g in enumerate(GLYPHS):
        if g == " ":
            continue
        l, t, r, b = font.getbbox(g)
        gi = Image.new("RGBA", (r - l + 2, asc + desc), (0, 0, 0, 0))
        ImageDraw.Draw(gi).text((1 - l, 0), g, font=font, fill=colour)
        if gi.width > cw - 1:
            gi = gi.resize((cw - 1, gi.height), Image.LANCZOS)
        im.alpha_composite(gi, ((cw - gi.width) // 2, i * ch + (ch - (asc + desc)) // 2 + 2))
    im.save(os.path.join(ART, name), optimize=True)
    return "%s/%s" % (REL, name)


def text_cells(lines, key_fmt, n, right, cy, cw, ch, strip, **kw):
    """n cell meters, keys key_fmt % 1 .. n, right edge at x = right, centred on cy."""
    for c in range(n):
        lines.append(L("meter", cx=right - (n - c) * cw + cw // 2, cy=cy, w=cw, h=ch, key=key_fmt % (c + 1), strip=strip,
                       frames=len(GLYPHS), **kw))


def pos_strip():
    """lpos: the value meter, segments of the line's 7 px steps; frame n lights segments 1 .. n, the top one white."""
    def draw(d, n, top):
        for k in range(1, n + 1):
            yc = top + line_y(k)
            d.rectangle([0, yc - 3, POS_W - 1, yc + 2], fill=WHITE if k == n else "#7FA2FF")
    return strip_png("lpos.png", POS_W, LCOLH, TFRAMES, draw)


def flash_strip(w, h):
    """rst_lit: frame 1 lights the RESET tile (a pale wash and a yellow ring), frame 0 is clear."""
    def draw(d, n, top):
        d.rounded_rectangle([3, top + 3, w - 10, top + h - 10], radius=12, fill=rgba(WHITE, 110), outline=YELLOW, width=7)
    return strip_png("lflash.png", w, h, 2, draw)


# ---------------------------------------------------------------- the layout

def L(kind, **kw):
    """One layout line; cy= and y= are screen coordinates here, the layout gets them + Y0."""
    parts = [kind]
    for k, v in kw.items():
        if v is None:
            continue
        if k in ("cy", "y"):
            v = v + Y0
        if isinstance(v, str) and (" " in v or v == "" or "," in v and k == "label"):
            v = '"%s"' % v
        parts.append("%s=%s" % (k, v))
    return " ".join(parts)


# 0.5 stage 3 (the build spec, sections 1.3 and 4; boards F1 to F5 of set 15): the LFO tab has five sub-pages, LFO,
# Shape, Steps, Scan and Random, in the order of their qlinks lines. The header of all five (the owner, O25 layout,
# 2026-12-08): five page keys LFO, SHAPE, STEPS, SCAN, RANDOM of 118 x 48 from the left edge (kit patch 05, subpage=0 .. 4,
# one trigger lfo_go), the stripes, then the small boxed logo at the right, as on the Dest pages. The big logo is gone.
# The lower half is the same on all five (U 20): the wave window, SYNC and PHASE RESET (202 x 200 each since 0.5) and the
# TRACE keys under them (trace, index 91).
LFO_PAGES = ("LFO", "Shape", "Steps", "Scan", "Random")
PK_X, PK_W, PK_H, PK_GAP = 12, 118, 48, 4      # the page keys: x of the first, size, the gap between two
TY, TH, TW = 66, 200, 202                      # the upper half: its top, its height, a tile's width
SY, SX, RX, SH = 278, 854, 1064, 200           # SYNC and PHASE RESET (F1): top, x of each, height
TRX, TRY, TRW, TRH = 854, 486, 412, 130        # the TRACE panel (F1)
HINT = "#3D4247"                               # the hint lines (as the Scan page of 0.4.3)
# The sliders reuse the kit's strips of 0.4.9 (604 and 176 wide, 44 high): each new slider size is a new film strip of
# 128 frames, 13.6 MB of RAM at 604 px (U 116). So SKEW is 604 wide (the board: 576) in a panel of 630 (the board: 608),
# and SMOOTH is 176 (the board: 150); AMOUNT and VARIANCE are 164 as RANGE (the boards: 202), so that their grey copies
# share RANGE's grey strip (101 frames, 3.1 MB a size).


def lfo_key_pics(name, w=PK_W, h=PK_H):
    """A page key of the LFO tab, its name baked (MPC draws a button's live label in one colour): white with ink text, and
    lit (the shown sub-page) blue and pressed with white text, as the Dest view keys LEVEL, WAVE, OUT (seg_pics)."""
    def pic(on):
        d = 1.5 if on else -1.5
        body = text(w / 2 + d, h / 2 + d + 7, name, 18, WHITE if on else INK, "middle", 0.36)
        return svg(w, h, qbutton(w, h, BLUE if on else WHITE, pressed=on, shadow=3, body=""
                                 ) + body)
    n = name.lower()
    return write("pkey_%s.svg" % n, pic(False)), write("pkey_%s_on.svg" % n, pic(True))


def lfo_band():
    """The header of the LFO tab (screen y 0 .. 57): the cream ground, the red stripes after the page keys, the logo on its
    cream plate with an ink border at the right (as dest_band), and the 3 px ink rule."""
    x1 = PK_X + 5 * PK_W + 4 * PK_GAP + 22
    o = stripes(x1, 18, PLATE[0] - 16 - x1, 24, bar=14, gap=10)
    o += '<rect x="%g" y="%g" width="%g" height="%g" rx="10" fill="%s" stroke="%s" stroke-width="3"/>' % (
        PLATE[0] + 1.5, PLATE[1] + 1.5, PLATE[2] - 3, PLATE[3] - 3, CREAM, INK)
    lg, _ = logo_centred(PLATE[0] + PLATE[2] / 2, PLATE[1] + PLATE[3] / 2, 22)
    return o + lg + '<rect y="54" width="1280" height="3" fill="%s"/>' % INK


def mini_window(x, y, w, h, pts, colour=YELLOW, dim=None):
    """A small dark window with a dotted line through pts (0 .. 1 by 0 .. 1, y up), and an optional dim line."""
    o = panel(x, y, w, h, WIN, WIN, 1, 8)
    for line, c in ((dim, "#5A5440"), (pts, colour)):
        if not line:
            continue
        for px, py in line:
            o += '<rect x="%.1f" y="%.1f" width="4" height="3" fill="%s"/>' % (x + 6 + px * (w - 16), y + 5 + (1 - py) * (h - 13), c)
    return o


def skew_points(s, n=24):
    import math
    out = []
    for i in range(n):
        t = (i + 0.5) / n
        u = 0.5 * t / s if t < s else (0.5 if s >= 1 else 0.5 + 0.5 * (t - s) / (1 - s))
        out.append((t, 0.5 + 0.45 * math.sin(2 * math.pi * u)))
    return out


def smooth_points(n=40):
    """the board's SMOOTH picture: a staircase (dim) and the same after a one-pole slew"""
    stair = [(i / n, min(1, int(i / n * 8) / 7.0) * 0.9 + 0.05) for i in range(n)]
    out, y = [], stair[0][1]
    for x, v in stair:
        y += 0.35 * (v - y)
        out.append((x, y))
    return out, stair


def grey_key(x, y, w, h, lab, size=18):
    """an unlit key in grey, its label in grey (a stepper key while its panel is grey)"""
    return '<g transform="translate(%d %d)">%s</g>' % (x, y, grey_seg_box(w, h, False)) + text(
        x + w / 2 - 1.5, y + h / 2 + size * 0.36 - 1.5, lab, size, GREY_TX, "middle")


def tab_lfo(lines):
    """LFO: five Q-Link sub-pages (0.5 stage 3). The header's page keys and the lower half are on all five."""
    body = lfo_band()
    lines.append("[tab LFO]")
    lines.append("art file=%s" % "@LFO")       # replaced below by the page picture's path
    # the page keys: one button each on lfo_go, on no bank (so on all five sub-pages), lit while its sub-page shows
    for i, name in enumerate(("LFO", "SHAPE", "STEPS", "SCAN", "RANDOM")):
        off, on = lfo_key_pics(name)
        lines.append(L("button", cx=PK_X + i * (PK_W + PK_GAP) + PK_W // 2, cy=4 + PK_H // 2, w=PK_W, h=PK_H, label="",
                       key="lfo_go", img=off, img_on=on, subpage=i))
    bank_lfo(lines)
    bank_shape(lines)
    bank_steps(lines)
    bank_scan(lines)
    bank_random(lines)
    lower_half(lines)
    body += lower_half_art()
    for name in LFO_PAGES:
        lines.append('qlinks "%s" = %s' % (name, LFO_QLINKS[name]))
    path = write("page_lfo.svg", page(body))
    lines[lines.index("art file=@LFO")] = "art file=%s" % path


# the owner's LFO tab banks (O4, 2026-12-08): LFO and Scan as 0.4.9, Shape: Skew, Smooth, Reverse; Steps: Steps (0.5.7:
# Quantize moved to each Dest bank); Random: Amount, Variance. MIDI OUT is on the Route sub-page with no Q-Link (the owner,
# 2026-12-06).
LFO_QLINKS = {"LFO": "table,morph,rate,phase,sync,reset", "Shape": "skew,smooth,reverse", "Steps": "steps",
              "Scan": "scan_on,scan_mode,scan_cycles,scan_range,scan_shape", "Random": "rnd_amount,rnd_variance"}


def row_art(lines, name, body, bank, when=None):
    lines.append(L("art", file=write(name, svg(1280, TH + 8, body)), x=0, y=TY, w=1280, h=TH + 8, banks=bank, when=when))


def bank_lfo(lines):
    """F1: the tiles Table, Position, Rate (wide, with Rate Range) and Phase, as 0.4.9."""
    xs = [12, 220, 428, 1064]
    RW = 630
    sliders = [("TABLE", "table", 54, TW), ("POSITION", "morph", 54, TW), ("RATE", "rate", 32, RW), ("PHASE", "phase", 54, TW)]
    row = ""
    for (cap, key, vs, w), x in zip(sliders, xs):
        row += panel(x, 0, w, TH, WHITE) + text(x + 16, 34, cap, 18, CAP, spacing=1.5)
        wide = w > TW
        lines.append(L("slider_h", cx=x + w // 2, cy=TY + (105 if wide else 90), w=w - 26, h=44, label=cap, key=key, ns=0, vs=vs,
                       bw=w - 4, banks="LFO"))
    row_art(lines, "row_lfo.svg", row, "LFO")
    rr_off, rr_on = seg_pics(148, 44)
    lines.append(L("enum_h", cx=xs[2] + RW - 12 - 222, cy=TY + 30, label="", key="rate_band", options="NORMAL,SUPER SLOW,TURBO SLOW",
                   sw=148, sh=44, img=rr_off, img_on=rr_on, banks="LFO"))


def bank_shape(lines):
    """F2: the REVERSE tile (a tap tile as SCAN), SKEW (a slider and pictures of the peak at Skew 0, 50 and 100 %) and
    SMOOTH (a slider and a picture). The owner's hints (2026-12-08): "tap to reverse", "tap to play forward" (item 23,
    changed by the owner), "0 %", "50 %", "100 %", "rounds the corners"."""
    bank = "Shape"
    off, on = tap_tile("reverse", 210, TH, "REVERSE", [("OFF", "tap to reverse"), ("ON", "tap to play forward")],
                       [WHITE, BLUE], [INK, WHITE])
    lines.append(L("toggle", cx=12 + 105, cy=TY + TH // 2, w=210, h=TH, label="REVERSE", key="reverse", ns=0, img=off,
                   img_on=on, banks=bank))
    KX, KW = 230, 630                           # SKEW
    MX, MW = KX + KW + 8, 1268 - (KX + KW + 8)  # SMOOTH: 868 .. 1268
    row = panel(KX, 0, KW, TH, WHITE) + text(KX + 16, 34, "SKEW", 18, CAP, spacing=1.5)
    lines.append(L("slider_h", cx=KX + KW // 2, cy=TY + 66, w=KW - 26, h=44, label="SKEW", key="skew", ns=0, vs=26,
                   bw=KW - 26, banks=bank))
    for j, (s, lab) in enumerate(((0.001, "0 %"), (0.5, "50 %"), (0.999, "100 %"))):
        px = KX + 16 + j * 206
        row += mini_window(px, 142, 92, 50, skew_points(s)) + text(px + 102, 173, lab, 15, HINT, italic=False)
    row += panel(MX, 0, MW, TH, WHITE) + text(MX + 16, 34, "SMOOTH", 18, CAP, spacing=1.5)
    lines.append(L("slider_h", cx=MX + 16 + 88, cy=TY + 76, w=176, h=44, label="SMOOTH", key="smooth", ns=0, vs=26, bw=190,
                   banks=bank))
    sm, stair = smooth_points()
    row += mini_window(MX + 206, 52, MW - 222, 96, sm, dim=stair)
    row += text(MX + 16, TH - 18, "rounds the corners", 15, HINT, italic=False)
    row_art(lines, "row_shape.svg", row, bank)


# The rows of direct keys (variant C of check 9, passed on the device 2026-12-09, the owner's O19): a hidden option list
# (steps_keys) as an enum_h, then a stepper (- and + keys, steps_prev and steps_next, and a readout). The last segment of
# a row is the value off the row (option "Other"): it has no label of its own, and while it is the selected one a readout
# of the value lies over it (the owner, 2026-12-09: the key shows the value off the row, not a word). A tap on it changes
# nothing (engine.c row_keys_set). On the row, it is an empty key. 0.5.7: Quantize and its row moved to the QUANT view
# of each Dest page (quant_view), and the STEPS row has the upper half to itself.
STEPS_KEYS = ["OFF", "2", "3", "4", "6", "8", "12", "16", "24", "32"]
RK_GAP = 2                                       # the kit's segment gap
ST_KW, ST_RW = 76, 80                            # the stepper: -, the readout, + (ends at 1254)
SK_Y, SK_H, SK_W, SK_X0 = 56, 120, 86, 28        # 0.5.7: the STEPS keys (row coordinates): top, height, width, first x


def bank_steps(lines):
    """F3, 0.5.7 (the owner's pick of 2026-12-09, render steps_new of the mock-up): the STEPS row alone in one panel as
    high as the upper half: the title and the owner's hint "steps in one cycle" on one line, 10 keys and the off-row key
    of 86 x 120 (76 x 76 before), a line, and the stepper 2 to 32 at the right with keys as high as the row."""
    bank = "Steps"
    # The order of the lines: the row of keys, then the off-row readout, then the rest. A readout must come after its
    # keys (a later widget lies on top), and before any other widget of the sub-page that the kit bakes: the kit gives a
    # when= readout an image of the tab's ground (34 px above it), and the images lie in the order of their first
    # widget, so the sub-page's picture (the row art, the stepper's readout) must come after it to cover that image.
    rest, lines = lines, []
    b_off, b_on = button_pics(ST_KW, SK_H)
    row = panel(12, 0, 1256, TH, WHITE) + text(28, 36, "STEPS", 18, CAP, spacing=1.5)
    row += text(112, 35, "steps in one cycle", 14, HINT, italic=False)
    n = len(STEPS_KEYS) + 1
    s_off, s_on = seg_pics(SK_W, SK_H)
    cy = TY + SK_Y + SK_H // 2
    keys = L("enum_h", cx=SK_X0 + (n * SK_W + (n - 1) * RK_GAP) // 2, cy=cy, label="", key="steps_keys",
             options=",".join(STEPS_KEYS) + ",", sw=SK_W, sh=SK_H, img=s_off, img_on=s_on, banks=bank)
    ox = SK_X0 + (n - 1) * (SK_W + RK_GAP)      # the off-row key: the value over the lit (pressed) segment
    off = L("readout", cx=ox + SK_W // 2 + 2, cy=cy + 2, w=SK_W - 8, h=44, label="", key="steps", box=0, tsize=30,
            tcolor="FDFDFD", tweight="bold", when="steps_keys:Other", banks=bank)
    sx = ox + SK_W + 14                         # the line between the row and the stepper
    row += '<rect x="%d" y="%d" width="3" height="%d" rx="1.5" fill="%s"/>' % (sx, SK_Y + 8, SK_H - 16, INK)
    px = 1254 - 2 * ST_KW - ST_RW               # the stepper ends at 1254 as before
    lines.append(L("button", cx=px + ST_KW // 2, cy=cy, w=ST_KW, h=SK_H, label="-", key="steps_prev", img=b_off,
                   img_on=b_on, banks=bank))
    lines.append(L("readout", cx=px + ST_KW + ST_RW // 2, cy=cy - 10, w=ST_RW, h=44, label="", key="steps", box=0,
                   tsize=32, tcolor="15171C", tweight="bold", banks=bank))
    row += text(px + ST_KW + ST_RW / 2, SK_Y + SK_H / 2 + 34, "2 to 32", 13, HINT, "middle", italic=False)
    lines.append(L("button", cx=px + ST_KW + ST_RW + ST_KW // 2, cy=cy, w=ST_KW, h=SK_H, label="+", key="steps_next",
                   img=b_off, img_on=b_on, banks=bank))
    row_art(lines, "row_steps.svg", row, bank)
    rest += [keys, off] + lines


# 0.5.2 (the owner, 2026-12-09): Scan Mode RANDOM has its own seed, Scan Seed. In Mode RANDOM the CYCLES panel of the
# Scan sub-page is a SEED panel: a stepper (- key, a readout of scan_seed, + key, as the Random page's SEED, U 73) in
# place of the CYCLES keys, which RANDOM does not use. The panel has two conditions (Scan, and Mode RANDOM), and a when=
# takes one, so it follows the key the engine derives from both (engine.c derive_scan_pane, as dN_outfmt on the Dest
# pages): scan_pane Grey-Cycles, Grey-Seed (Scan off), Cycles, Seed (Scan on). Each state has its own picture of the
# panel, a little larger than the panel so that its edge lies on the cream ground between the panels.
PANE = ("Grey-Cycles", "Grey-Seed", "Cycles", "Seed")            # = params.json scan_pane, engine.c derive_scan_pane
CY_X, CY_W = 644, 624                                            # the CYCLES / SEED panel (row coordinates, y 0 .. 96)
SD_X, SD_KW, SD_KH, SD_GAP = 756, 76, 66, 66                     # the SEED stepper: - at 756, readout, + (Random's sizes)


def bank_scan(lines):
    """F4: the SCAN tile, then two rows of panels: MODE (SMOOTH, STEP, RANDOM) and CYCLES (SEED in Mode RANDOM, 0.5.2);
    RANGE, SHAPE and ON TRIGGER (RESTART, RUN ON, scan_trig). While Scan is off every control but the tile is a grey
    picture (0.4.7, S2.2 item 10a, ON TRIGGER too: U 94). Hints: "glide, step, or random" (the owner, 2026-12-08, item
    30), "a trigger restarts the scan" (item 31), SEED "0 to 99" (0.5.2), the rest as 0.4.9."""
    bank = "Scan"
    off, on = tap_tile("scan", 210, TH, "SCAN", [("OFF", "tap to scan"), ("ON", "tap to stop")], [WHITE, BLUE], [INK, WHITE])
    lines.append(L("toggle", cx=12 + 105, cy=TY + TH // 2, w=210, h=TH, label="SCAN", key="scan_on", ns=0, img=off,
                   img_on=on, banks=bank))
    PN = [("MODE", 230, 0, 406, ("glide, step,", "or random")),
          ("RANGE", 230, 104, 380, ("up from", "Position")), ("SHAPE", 618, 104, 301, ("up and back,", "or jump")),
          ("ON TRIGGER", 927, 104, 341, ("a trigger", "restarts the scan"))]
    for state, ink, sub, stroke in ((1, CAP, HINT, BLUE), (0, GREY_TX, GREY_TX, GREY_LN)):
        row = ""
        for cap, x, y, w, hint in PN:
            row += panel(x, y, w, 96, WHITE if state else GREY_BG, stroke) + text(x + 16, y + 30, cap, 18, ink, spacing=1.5)
            row += text(x + 16, y + 54, hint[0], 14, sub, italic=False) + text(x + 16, y + 72, hint[1], 14, sub, italic=False)
        row_art(lines, "row_scan_%s.svg" % ("on" if state else "off"), row, bank, "scan_on:%d" % state)
    # the CYCLES / SEED panel: one picture per scan_pane state, 4 px larger than the panel on each side (cream there)
    for k, name in enumerate(PANE):
        grey, seed = k < 2, k % 2 == 1
        ink, sub, stroke = (GREY_TX, GREY_TX, GREY_LN) if grey else (CAP, HINT, BLUE)
        cap, hint = ("SEED", ("0 to 99", "")) if seed else ("CYCLES", ("LFO cycles", "for one scan"))
        o = '<rect width="%d" height="104" fill="%s"/>' % (CY_W + 8, CREAM)
        o += panel(4, 4, CY_W, 96, GREY_BG if grey else WHITE, stroke) + text(20, 34, cap, 18, ink, spacing=1.5)
        o += text(20, 58, hint[0], 14, sub, italic=False) + text(20, 76, hint[1], 14, sub, italic=False)
        if seed and grey:
            kx, ky = SD_X - CY_X + 4, 4 + 11 + (76 - SD_KH) // 2
            o += grey_key(kx, ky, SD_KW, SD_KH, "-", 26) + grey_key(kx + SD_KW + SD_GAP, ky, SD_KW, SD_KH, "+", 26)
        lines.append(L("art", file=write("pane_scan_%d.svg" % k, svg(CY_W + 8, 104, o)), x=CY_X - 4, y=TY - 4,
                       w=CY_W + 8, h=104, banks=bank, when="scan_pane:" + name))
    SEGS = (("scan_mode", "SMOOTH,STEP,RANDOM", 92, 342, 0, "scan_on:1", "scan_on:0"),
            ("scan_cycles", "2,4,8,16,32,64", 82, 756, 0, "scan_pane:Cycles", "scan_pane:Grey-Cycles"),
            ("scan_shape", "BOUNCE,WRAP", 92, 718, 104, "scan_on:1", "scan_on:0"),
            ("scan_trig", "RESTART,RUN ON", 92, 1073, 104, "scan_on:1", "scan_on:0"))
    on_wh, off_wh = dict(banks=bank, when="scan_on:1"), dict(banks=bank, when="scan_on:0")
    for key, opts, sw, x0, y, w_on, w_off in SEGS:
        n = len(opts.split(","))
        cx, cy = x0 + (n * sw + (n - 1) * 2) // 2, TY + y + 11 + 38
        s_off, s_on = seg_pics(sw, 76)
        lines.append(L("enum_h", cx=cx, cy=cy, label="", key=key, options=opts, sw=sw, sh=76, img=s_off, img_on=s_on,
                       banks=bank, when=w_on))
        strip, rw = grey_seg_strip(key, opts.split(","), sw, 76)
        lines.append(L("meter", cx=cx, cy=cy, w=rw, h=76, key=key, strip=strip, frames=n, banks=bank, when=w_off))
    # the SEED stepper (Mode RANDOM): the keys while Scan is on, the readout in ink, or in grey over the grey keys
    b_off, b_on = button_pics(SD_KW, SD_KH)
    scy = TY + 11 + 38
    seed_on, seed_off = dict(banks=bank, when="scan_pane:Seed"), dict(banks=bank, when="scan_pane:Grey-Seed")
    lines.append(L("button", cx=SD_X + SD_KW // 2, cy=scy, w=SD_KW, h=SD_KH, label="-", key="scan_seed_prev", img=b_off,
                   img_on=b_on, **seed_on))
    lines.append(L("button", cx=SD_X + SD_KW + SD_GAP + SD_KW // 2, cy=scy, w=SD_KW, h=SD_KH, label="+", key="scan_seed_next",
                   img=b_off, img_on=b_on, **seed_on))
    for wh, col in ((seed_on, "15171C"), (seed_off, "9E998F")):
        lines.append(L("readout", cx=SD_X + SD_KW + SD_GAP // 2, cy=scy, w=62, h=50, label="", key="scan_seed", box=0,
                       tsize=32, tcolor=col, tweight="bold", **wh))
    rcx, rcy = 342 + 82 + 40, TY + 104 + 50     # RANGE: the 164 px slider of 0.4.9, its value text under it
    lines.append(L("slider_h", cx=rcx, cy=rcy - 12, w=164, h=44, label="RANGE", key="scan_range", ns=0, vs=20, bw=200, **on_wh))
    lines.append(L("meter", cx=rcx, cy=rcy - 12, w=164, h=44, key="scan_range", strip=grey_range_strip(),
                   frames=GREY_RANGE_FR, **off_wh))
    lines.append(L("readout", cx=rcx, cy=rcy - 12 + 22 + 2 + 13, w=200, h=26, label="", key="scan_range", box=0, tsize=20,
                   tcolor="15171C", tweight="semibold", **off_wh))   # the slider's own value text (under it)


def bank_random(lines):
    """F5: MODE (OFF, ADD, REPLACE), KIND (STEPPED, SMOOTH), the sliders AMOUNT and VARIANCE, the steppers STEPS (1 to 16)
    and SEED (0 to 99). While Random is off (F5b) KIND, AMOUNT, VARIANCE, STEPS and SEED are grey pictures; in REPLACE
    (F5c) AMOUNT is ("used in ADD only"). The hints are the owner's (2026-12-08, items 32 to 40)."""
    bank = "Random"
    PN = [("MODE", 12, 312), ("KIND", 332, 216), ("AMOUNT", 556, 228), ("VARIANCE", 792, 228)]
    MODE_HINT = ("no random line", "adds a random line to the wave", "the random line is the wave")
    HINTS = {"KIND": "the random line", "AMOUNT": "how much is added", "VARIANCE": "how far it strays"}
    SX0 = 1028                                  # the STEPS and SEED panel
    for mode in range(3):
        row = ""
        for cap, x, w in PN:
            grey = mode == 0 and cap != "MODE" or mode == 2 and cap == "AMOUNT"
            row += panel(x, 0, w, TH, GREY_BG if grey else WHITE, GREY_LN if grey else BLUE)
            row += text(x + 16, 34, cap, 18, GREY_TX if grey else CAP, spacing=1.5)
            hint = MODE_HINT[mode] if cap == "MODE" else "used in ADD only" if mode == 2 and cap == "AMOUNT" else HINTS[cap]
            row += text(x + 16, TH - 18, hint, 15, GREY_TX if grey else HINT, italic=False)
        grey = mode == 0
        row += panel(SX0, 0, 240, TH, GREY_BG if grey else WHITE, GREY_LN if grey else BLUE)
        for cap, rng, y in (("STEPS", "1 to 16", 0), ("SEED", "0 to 99", 92)):
            row += text(SX0 + 14, y + 22, cap, 15, GREY_TX if grey else CAP, spacing=1.5)
            row += text(SX0 + 228, y + 22, rng, 12, GREY_TX if grey else HINT, "end", italic=False)
            if grey:
                row += grey_key(SX0 + 12, y + 30, 76, 66, "-", 26) + grey_key(SX0 + 154, y + 30, 76, 66, "+", 26)
        row_art(lines, "row_random_%d.svg" % mode, row, bank, "rnd_mode:%d" % mode)
    m_off, m_on = seg_pics(98, 100)
    lines.append(L("enum_h", cx=12 + 156, cy=TY + 100, label="", key="rnd_mode", options="OFF,ADD,REPLACE", sw=98, sh=100,
                   img=m_off, img_on=m_on, banks=bank))
    live = [dict(banks=bank, when="rnd_mode:1"), dict(banks=bank, when="rnd_mode:2")]
    grey = [dict(banks=bank, when="rnd_mode:0")]
    kcx = 332 + 108
    lines.append(L("enum_h", cx=kcx, cy=TY + 100, label="", key="rnd_kind", options="STEPPED,SMOOTH", sw=98, sh=100, img=m_off,
                   img_on=m_on, banks=bank, when="rnd_mode:1"))
    lines.append(L("enum_h", cx=kcx, cy=TY + 100, label="", key="rnd_kind", options="STEPPED,SMOOTH", sw=98, sh=100, img=m_off,
                   img_on=m_on, banks=bank, when="rnd_mode:2"))
    strip, rw = grey_seg_strip("rnd_kind", ["STEPPED", "SMOOTH"], 98, 100)
    lines.append(L("meter", cx=kcx, cy=TY + 100, w=rw, h=100, key="rnd_kind", strip=strip, frames=2, **grey[0]))
    gs = grey_range_strip()
    for key, x, lit in (("rnd_amount", 556, (1,)), ("rnd_variance", 792, (1, 2))):
        cx, cy = x + 114, TY + 76
        for m in range(3):
            wh = dict(banks=bank, when="rnd_mode:%d" % m)
            if m in lit:
                lines.append(L("slider_h", cx=cx, cy=cy, w=164, h=44, label=key.upper(), key=key, ns=0, vs=26, bw=200, **wh))
            else:
                lines.append(L("meter", cx=cx, cy=cy, w=164, h=44, key=key, strip=gs, frames=GREY_RANGE_FR, **wh))
                lines.append(L("readout", cx=cx, cy=cy + 22 + 2 + 16, w=200, h=32, label="", key=key, box=0, tsize=26,
                               tcolor="9E998F", tweight="semibold", **wh))
    b_off, b_on = button_pics(76, 66)
    for key, y in (("rnd_steps", 30), ("rnd_seed", 122)):
        cy = TY + y + 33
        for wh in live:
            lines.append(L("button", cx=SX0 + 12 + 38, cy=cy, w=76, h=66, label="-", key=key + "_prev", img=b_off,
                           img_on=b_on, **wh))
            lines.append(L("button", cx=SX0 + 154 + 38, cy=cy, w=76, h=66, label="+", key=key + "_next", img=b_off,
                           img_on=b_on, **wh))
        for wh, col in ((live[0], "15171C"), (live[1], "15171C"), (grey[0], "9E998F")):
            lines.append(L("readout", cx=SX0 + 120, cy=cy, w=62, h=50, label="", key=key, box=0, tsize=32, tcolor=col,
                           tweight="bold", **wh))


def lower_half(lines):
    """The lower half of all five sub-pages (F1): SYNC and PHASE RESET (202 x 200), TRACE (LIVE, PAUSE, OFF) under them,
    and the wave window's computed columns."""
    off, on = tap_tile("sync", TW, SH, "SYNC", [("TEMPO", "tap for Free"), ("FREE", "tap for Tempo")], [WHITE, BLUE],
                       [INK, WHITE])
    lines.append(L("toggle", cx=SX + TW // 2, cy=SY + SH // 2, w=TW, h=SH, label="SYNC", key="sync", ns=0, img=off, img_on=on))
    # Reset, back to front: the tile (art), the flash (a display-only meter, lit for 0.25 s after each reset: tap, Q-Link,
    # note) and a see-through button that takes the taps. A meter over the button took the taps (device, 2026-11-23).
    off, _ = tap_tile("reset", TW, SH, "PHASE", [("RESET", "tap"), ("RESET", "tap")], [RED, RED_DK], [WHITE, WHITE],
                      pressed_on=True)
    lines.append(L("art", file=off, x=RX, y=SY, w=TW, h=SH))
    lines.append(L("meter", cx=RX + TW // 2, cy=SY + SH // 2, w=TW, h=SH, key="rst_lit", strip=flash_strip(TW, SH), frames=2))
    clear = write("reset_hit.svg", svg(TW, SH, '<rect width="%d" height="%d" fill="#000" fill-opacity="0"/>' % (TW, SH)))
    dim = write("reset_hit_on.svg", svg(TW, SH, '<rect x="2" y="2" width="%d" height="%d" rx="12" fill="%s" opacity="0.3"/>' % (
        TW - 9, SH - 9, INK)))
    lines.append(L("button", cx=RX + TW // 2, cy=SY + SH // 2, w=TW, h=SH, label="", key="reset", img=clear, img_on=dim))
    t_off, t_on = seg_pics(124, 78)
    lines.append(L("enum_h", cx=TRX + 14 + (3 * 124 + 4) // 2, cy=TRY + 40 + 39, label="", key="trace", options="LIVE,PAUSE,OFF",
                   sw=124, sh=78, img=t_off, img_on=t_on))
    WX, WY, WW, WH = 12, 278, 826, 338
    x0 = WX + (WW - TCOL * COLW) // 2
    top = WY + 44
    lstrip, hstrip = line_strip(), head_strip()
    for key, strip in (("lw", lstrip), ("lp", hstrip)):
        for c in range(TCOL):
            lines.append(L("meter", cx=x0 + COLW * c + COLW // 2, cy=top + LCOLH // 2, w=COLW, h=LCOLH,
                           key="%s_%02d" % (key, c + 1), strip=strip, frames=TFRAMES))
    px = x0 + TCOL * COLW + 6
    lines.append(L("meter", cx=px + POS_W // 2, cy=top + LCOLH // 2, w=POS_W, h=LCOLH, key="lpos", strip=pos_strip(),
                   frames=TFRAMES))


def lower_half_art():
    """the tab-wide art of the lower half: the wave window (the shaped wave since 0.5 stage 3: Steps, Reverse, Skew and
    Random; engine.c trace_compute), the value meter's unlit segments, the TRACE panel"""
    WX, WY, WW, WH = 12, 278, 826, 338
    o = window(WX, WY, WW, WH) + text(WX + 18, WY + 34, "WAVE", 18, WHITE, spacing=1.5)
    x0 = WX + (WW - TCOL * COLW) // 2
    top = WY + 44
    o += '<path d="M%d %dH%d" stroke="%s" stroke-width="2" stroke-dasharray="8 8"/>' % (
        x0, top + line_y(20), x0 + TCOL * COLW, BLUE)                # the value 0 (frame 20)
    px = x0 + TCOL * COLW + 6
    for k in range(1, TFRAMES):
        o += '<rect x="%d" y="%d" width="%d" height="6" fill="#262B38"/>' % (px, top + line_y(k) - 3, POS_W)
    o += panel(TRX, TRY, TRW, TRH, WHITE) + text(TRX + 16, TRY + 30, "TRACE", 18, CAP, spacing=1.5)
    return o


# ---------------------------------------------------------------- the destination pages (skin v2)

TCOL, TFRAMES, COLW, COLH = 64, 40, 12, 260            # engine.c TCOL / TFRAMES; the handoff's frame of 12 x 260
OW_X, OW_Y, OW_W, OW_H, COL_X0 = 234, 76, 792, 260, 246  # the output window, and the left edge of column 1
# Format where the Channel stepper was (0.4.3, lanes only): left edge x 446 (the panel title's x), the first row's top
# at y 420, under the panel title "DESTINATION" and the caption FORMAT. The kit's enum_h takes cy as the centre of its
# FIRST row (the 0.4.2 device grab: 7-BIT's top at y 420 with cy 466), so cy stays 420 + 46. The render of
# 2026-12-06 drew cy as the centre of the whole 2 x 2 group and used 515: on the device that puts the second row at
# y 563 .. 654, past the plugin area (the kit's EDGE warning). 466 gives the render's look on the device.
FMT_CX, FMT_CY = 446 + 105, 420 + 46
GREY = "#9A968C"
# The wave bars of each Dest window in the destination's colour (the owner, 2026-12-06): D3 in a lighter WINE, because
# WINE is dark on the window
WAVE_FILL = (PEACH, SURF, "#AE657C", LIME)


def col_strip(d):
    """The column film strip of Dest d (the handoff of 2026-11-23): frame 0 empty, frame n a bar of n x 6 px up from y 250
    of the frame, 10 px wide at the left, a body of 40 % of the destination's colour over the window, with a cap of 6 px
    in the colour, on a clear ground."""
    from PIL import Image, ImageDraw
    cap = WAVE_FILL[d - 1]
    body = mix(cap, WIN, 0.4)
    name = "col_%d.png" % d
    im = Image.new("RGBA", (COLW, COLH * TFRAMES), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    for n in range(1, TFRAMES):
        top, bot = n * COLH + 250 - n * 6, n * COLH + 250
        dr.rectangle([0, top, 9, bot - 1], fill=body)
        dr.rectangle([0, top, 9, top + 5], fill=cap)
    im.save(os.path.join(ART, name), optimize=True)
    return "%s/%s" % (REL, name)


# 0.4.7 (the owner, S2.2 item 5): live MIN and MAX lines in each Dest window, "as long as the performance/hardware impact
# is negligible". The cheapest way: display-only meters bound to dN_min and dN_max themselves. MPC draws a meter from the
# parameter's value like the slider of the same key, so the lines need no new parameter and no report of the engine
# (REPORT_KEYS): a tap, a Q-Link, automation or a project load moves them. The value v (0 .. 1 = 0 .. 100 %) maps as the
# window's bars do (engine.c col_frame: frame 1 + round(38 v), its top at y 250 - 6 x frame of the column): frame k of the
# line's strip = the value k / 38, its line 2 px high just above the cap of bar frame 1 + k, where a clipped bar flattens
# (CLIP) or the bars end (SCALE). So 39 frames: the bars' own 39 heights (30 would put the line up to 3 px off a flat
# bar), 39 x 230 = 8970 px, under the strip limit of 12288. The meter spans only the rows the line reaches (column y 14
# .. 243).
# 0.4.8 (device, 2026-12-07): 0.4.7 drew each line as 8 dashes (8 meters per line, 16 per window). A 20 Hz Min/Max sweep
# cost +6.4 % of a core on MPC's main thread (39.0 % against 32.6 % on 0.4.6). That is the cost of one meter update:
# 20 changes a second x 8 dashes = 160 updates, about 0.04 % each, the same as one column report of the Trace Probe
# (120 a second +5 to 7 %) for a component of 4 times the area. So the count of meters that redraw drives the cost, not
# their size (the Trace Probe's curve levels off near +40 %: the cost follows the components that change per frame).
# Now each line is ONE meter across the 64 columns (x 246 .. 1014): 1 update per change, 2 line meters per window. Its
# frames are its own 768 x 230 (kit NOTES "reported by other forks": numFrames = count, frames of the meter's own w x h),
# so the one strip costs 768 x 230 x 39 x 4 = 27.6 MB decoded per load, against 1.72 MB for the 48 px dash.
# 0.4.9 (device, 2026-12-08): the cost follows the redrawn area, not the meter count. Each line meter frame is the full
# 230 px of the window's height, so a line of 384 / 576 / 768 px cost 36.3 / 40.9 / 46.3 % of a core under the 20 Hz
# sweep, about 2.6 points per 100 px of line width. The owner chose edge marks: no line across the window. For MIN and
# for MAX a short white mark at each side of the 64 columns, MARK_W px wide, 4 px high (the lines were 2), its bottom
# right above the cap of bar frame 1 + k, where a clamped bar flattens (the same 39 frames as the lines). Each mark
# starts at the window's inner white border (x 238 on the left, ends at 1022 on the right), so it reads as a tick of the
# frame: half over the 8 px margin, half over the first (last) column. 4 marks x 16 px = 64 px of redraw per window (0.4.9).
LINE_FR, MARK_T = TFRAMES - 1, 4
LINE_Y0 = 250 - TFRAMES * 6 + 6 - MARK_T              # 12: the top of the highest mark (value 1, frame 38) in a column
LINE_H = 250 - 6 - LINE_Y0                            # 232: down to the bottom of the lowest mark (value 0)
MARK_W = 16
MARK_X = (COL_X0 - 8, COL_X0 + TCOL * COLW + 8 - MARK_W)   # 238 (from the left border), 1006 (to the right one at 1022)
# 0.5.4 (device runs CP, M2 and M2S, 2026-12-09): the 4 marks cost about 5 points of "MPC 3 Main" in the 20 Hz Min/Max
# sweep, 2 marks about 2. The owner chose the split form: the MIN mark only at the left edge (x 238), the MAX mark only
# at the right edge (x 1006). 2 marks x 16 px = 32 px of redraw per window.
MARK_XK = {"min": MARK_X[:1], "max": MARK_X[1:]}


def line_top(k):
    """The top of bar frame 1 + k in a column (col_strip): the value k / 38."""
    return 250 - (1 + k) * 6


def range_mark_strip():
    from PIL import Image, ImageDraw
    im = Image.new("RGBA", (MARK_W, LINE_H * LINE_FR), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    for k in range(LINE_FR):
        y = k * LINE_H + line_top(k) - MARK_T - LINE_Y0
        dr.rectangle([0, y, MARK_W - 1, y + MARK_T - 1], fill=WHITE)
    name = "range_mark.png"
    im.save(os.path.join(ART, name), optimize=True)
    return "%s/%s" % (REL, name)


def big_button_pics(w, h, r=12):
    off = write("bbtn_%dx%d.svg" % (w, h), svg(w, h, qbutton(w, h, r=r, shadow=5)))
    on = write("bbtn_%dx%d_on.svg" % (w, h), svg(w, h, qbutton(w, h, BLUE, pressed=True, r=r, shadow=5)))
    return off, on


def on_pad_pics(w, h, d):
    """The On pad of Dest d (0.4.3, the owner's decision of 2026-12-06): the destination's fill with ON in its text
    colour while on, white with OFF while off. D3 (WINE) keeps the white ring of the Route keys. The off picture is one
    file for the pads without a ring: each distinct picture costs RAM at each skin load. D3's ring moves the ink border
    in by RING px, so its off picture differs and is a file of its own (test_params.py checks it by pixel)."""
    i = d - 1
    ring = RING if DEST_FILL[i] == WINE else 0
    def pic(on):
        body = text((w - 9) / 2, (h - 9) / 2 + 22, "ON" if on else "OFF", 64, DEST_TEXT[i] if on else INK, "middle", 2)
        return svg(w, h, qbutton(w, h, DEST_FILL[i] if on else WHITE, r=14, shadow=6, body=body, ring=ring))
    return write("pad_off_%d.svg" % d if ring else "pad_off.svg", pic(False)), write("pad_on_%d.svg" % d, pic(True))


def pad_pics(name, w, h, size, fill_on, ink_off, ink_on=WHITE, ring=0):
    """A small pad: fill_on with ON in ink_on while on, white with OFF in ink_off while off."""
    def pic(on):
        body = text((w - 9) / 2, (h - 9) / 2 + size * 0.36, "ON" if on else "OFF", size, ink_on if on else ink_off, "middle", 2)
        return svg(w, h, qbutton(w, h, fill_on if on else WHITE, r=12, shadow=5, body=body, ring=ring))
    return write("%s_off.svg" % name, pic(False)), write("%s_on.svg" % name, pic(True))


def lane_on_pic(d, w, h, size):
    """The lane pad of row Dd while on: the destination's fill with ON in its text colour (D3: the white ring)."""
    i = d - 1
    body = text((w - 9) / 2, (h - 9) / 2 + size * 0.36, "ON", size, DEST_TEXT[i], "middle", 2)
    return write("lpad_on_%d.svg" % d, svg(w, h, qbutton(w, h, DEST_FILL[i], r=12, shadow=5, body=body,
                                                         ring=RING if DEST_FILL[i] == WINE else 0)))


def page_key_pics(d, w, h, size):
    """The PAGE key of row Dd (its text baked, the button has no label): the destination's fill with "Dd" in its text
    colour, and the same pressed (D3: the white ring)."""
    i = d - 1
    body = text((w - 9) / 2, (h - 9) / 2 + size * 0.36, "D%d" % d, size, DEST_TEXT[i], "middle", 1)
    ring = RING if DEST_FILL[i] == WINE else 0
    return tuple(write("key_d%d%s.svg" % (d, sfx), svg(w, h, qbutton(w, h, DEST_FILL[i], pressed=pr, r=12, shadow=5,
                                                                    body=body, ring=ring)))
                 for sfx, pr in (("", False), ("_on", True)))


# The Route sub-page (0.4.0, the channel matrix): the lane columns and the grid rows, in screen coordinates
LANES = "abcd"
LX0, LPITCH, LW = 440, 206, 198          # lane A's column starts at x 440; four columns of 198 every 206
GY0, GPITCH, GH = 206, 103, 94           # D1's row starts at y 206; four rows of 94 every 103
LSY = 162                                # the middle of the lane steppers' row
# A lane's channel "CH 16" between its - key (box x + 4 .. 60 of the lane) and its + key (x + 138 .. 194). 0.4.7 had
# "CH" at 20 px and a number box of 43 px at tsize 36: MPC showed "CH ..." for 10 to 16 (device, 2026-12-07), as "16" is
# 40 px wide by the kit's measure (skin_check.text_w: Titillium at the tsize) and a Label keeps a border inside its box.
# 0.4.8: "CH" at 16 px (x + 60 .. 82, where 0.4.7's started), the number box x + 82 .. 138 (56 px) at tsize 32: "16"
# measures 36 px, a margin of 20 px (test_params.py wants 18 or more, the CC readout's margin that MPC shows; 0.4.7: 3).
CH_X, CH_W, CH_SIZE, CH_T = 82, 56, 16, 32
# 0.4.3: no OWN CH column; PAGE and ON spread over the DESTINATIONS panel (row ground x 16 .. 411, bar 16 .. 24)
KEY_W, PAGE_CX, ON_CX = 184, 24 + 92, 24 + 184 + 12 + 92      # keys x 24 .. 208 and 220 .. 404
# 0.4.3: the MIDI OUT pill, right of its caption, screen y 110 .. 174
MO_W, MO_H, MO_CX, MO_CY = 170, 64, 404 - 85, 142


def route_bank(lines):
    """DEST, sub-page "Route" (the channel matrix spec of 2026-12-04, the owner's "Accept all"): the destinations D1 to
    D4 by the lanes A to D. A lane is a MIDI channel (its stepper in the column head). A lit pad: the destination sends
    on that lane. The lanes are the only routing (0.4.3): a row with no lit pad sends nothing. Each row has a key to its
    Dest sub-page (kit patch 05, subpage=1 .. 4, spike S1) and the destination's ON key (red, the owner's decision of
    2026-12-06). MIDI OUT (moved from the LFO page in 0.4.3) is a pill under the panel title, with no Q-Link. The
    Q-Links are the 16 pads, one column per lane, D1 to D4 from the top.
    Colours (ELECTRIC WINE, variant D, 2026-12-06): each row's ground is its destination's 30% tint (D3 too since 0.4.7:
    the owner's S2.2 item 6, a solid WINE row read as special), with an 8 px bar in the fill at the left; the PAGE key
    and the lit lane pads take the fill. A lane's channel reads "CH 1" between its - and + keys (0.4.7, the owner's S2.2
    item 7: "CH" baked, the number a readout). On the WINE row the keys and
    the lit pads have a white ring."""
    bank = "Route"
    body = header("ROUTE", "")
    body += panel(12, 64, 404, 554, WHITE) + text(28, 96, "DESTINATIONS", 16, CAP, spacing=1.5)
    for x, cap in ((PAGE_CX, "PAGE"), (ON_CX, "ON")):
        body += text(x, 190, cap, 13, INK, "middle", 1, italic=False)
    # MIDI OUT (moved from the LFO page in 0.4.3): a baked caption and an On/Off pill, between the title and the
    # column labels (screen y 110 .. 174)
    body += text(28, 153, "MIDI OUT", 28, INK, spacing=2)
    mo_off, mo_on = pill_pics("midiout", MO_W, MO_H, 26)
    lines.append(L("toggle", cx=MO_CX, cy=MO_CY, w=MO_W, h=MO_H, label="MIDI OUT", key="output", ns=0, img=mo_off,
                   img_on=mo_on, banks=bank))
    body += panel(428, 64, 840, 554, WHITE) + text(444, 96, "LANES", 16, CAP, spacing=1.5)
    for j, ln in enumerate(LANES):
        x = LX0 + j * LPITCH
        body += text(x + LW / 2, 126, "LANE %s" % ln.upper(), 22, INK, "middle", 2)
        body += text(x + CH_X, LSY + 6, "CH", CH_SIZE, INK, "end", 0.5)  # "CH 1": the channel (S2.2 item 7)
        if j:
            body += '<rect x="%d" y="110" width="2" height="%d" fill="%s"/>' % (x - 5, GY0 - 3 - 110, GREY_LN)   # the head only
    # the rows: a ground in both panels (the 30% tint, all four alike) and an 8 px bar in the fill at the left edge
    for r in range(4):
        y = GY0 - 3 + r * GPITCH
        ground = DEST_TINT[r]
        for x0, x1 in ((16, 411), (432, 1264)):
            body += '<rect x="%d" y="%d" width="%d" height="100" fill="%s"/>' % (x0, y, x1 - x0, ground)
        body += '<rect x="16" y="%d" width="8" height="100" fill="%s"/>' % (y, DEST_FILL[r])
    lines.append(L("art", file=write("page_route.svg", page(body)), x=0, y=0, w=1280, h=628, banks=bank))
    keys = [page_key_pics(d, KEY_W, GH, 26) for d in range(1, 5)]
    on_pics = pad_pics("spad", KEY_W, GH, 34, RED, INK)                    # red ON keys (the owner, 2026-12-06)
    on_ring = pad_pics("spad_ring", KEY_W, GH, 34, RED, INK, ring=RING)    # the WINE row's ON key
    lp_off = write("lpad_off.svg", svg(194, GH, qbutton(194, GH, WHITE, r=12, shadow=5, body=text(
        (194 - 9) / 2, (GH - 9) / 2 + 34 * 0.36, "OFF", 34, GREY_TX, "middle", 2))))
    lp_on = [lane_on_pic(d, 194, GH, 34) for d in range(1, 5)]
    st_off, st_on = big_button_pics(56, 56)
    for j, ln in enumerate(LANES):
        x = LX0 + j * LPITCH
        lines.append(L("button", cx=x + 32, cy=LSY, w=56, h=56, label="-", key="lane_%s_chan_prev" % ln, img=st_off,
                       img_on=st_on, banks=bank))
        lines.append(L("readout", cx=x + CH_X + CH_W // 2, cy=LSY, w=CH_W, h=56, label="", key="lane_%s_chan" % ln, box=0,
                       tsize=CH_T, tcolor="15171C", tweight="bold", talign="left", banks=bank))
        lines.append(L("button", cx=x + 166, cy=LSY, w=56, h=56, label="+", key="lane_%s_chan_next" % ln, img=st_off,
                       img_on=st_on, banks=bank))
    for r in range(4):
        d, k = r + 1, "d%d" % (r + 1)
        cy = GY0 + r * GPITCH + GH // 2
        wine = DEST_FILL[r] == WINE
        lines.append(L("button", cx=PAGE_CX, cy=cy, w=KEY_W, h=GH, label="", key=k + "_go", img=keys[r][0], img_on=keys[r][1],
                       banks=bank, subpage=d))
        on_off, on_on = on_ring if wine else on_pics
        lines.append(L("toggle", cx=ON_CX, cy=cy, w=KEY_W, h=GH, label="ON", key=k + "_on", ns=0, img=on_off, img_on=on_on,
                       banks=bank))
        for j, ln in enumerate(LANES):
            lines.append(L("toggle", cx=LX0 + j * LPITCH + LW // 2, cy=cy, w=194, h=GH, label="", key="%s_lane_%s" % (k, ln),
                           ns=0, img=lp_off, img_on=lp_on[r], banks=bank))


PLATE = (895, 5, 373, 46)        # the Dest band's logo plate: x, y, w, h (outer edge of its 3 px border)


def dest_band(d):
    """The header of sub-page Dest d (screen y 0 .. 57): a full-width band in the destination's fill, the title in its
    text colour, the logo on a cream plate with an ink border, and the 3 px ink rule at the bottom. 0.5.7: the stripes
    after the title are gone, to make room for the fourth view key QUANT (variant A of the mock-up, the owner)."""
    fill, ink = DEST_FILL[d - 1], DEST_TEXT[d - 1]
    o = '<rect width="1280" height="54" fill="%s"/>' % fill
    o += text(20, 40, "DESTINATION %d" % d, 30, ink, spacing=1)
    # the logo's plate (0.4.7): x 895 .. 1268, y 5 .. 51 (keys end at 888), the logo's ink centred inside its border
    # (the owner, S2.2 item 1: 0.4.6 had 8 px left, 12 right, 5 above and none below)
    o += '<rect x="%g" y="%g" width="%g" height="%g" rx="10" fill="%s" stroke="%s" stroke-width="3"/>' % (
        PLATE[0] + 1.5, PLATE[1] + 1.5, PLATE[2] - 3, PLATE[3] - 3, CREAM, INK)
    lg, _ = logo_centred(PLATE[0] + PLATE[2] / 2, PLATE[1] + PLATE[3] / 2, 22)
    o += lg + '<rect y="54" width="1280" height="3" fill="%s"/>' % INK
    return write("band_%d.svg" % d, svg(1280, 57, o))


def window_title(d):
    """The output window's title of Dest d: a number tag in the fill (the digit in the text colour), then the title in
    white."""
    o = '<rect x="0" y="3" width="30" height="18" rx="3" fill="%s"/>' % DEST_FILL[d - 1]
    o += text(15, 17.5, str(d), 14, DEST_TEXT[d - 1], "middle")
    o += text(38, 18, "OUTPUT %d · ONE PERIOD" % d, 15, WHITE, spacing=1.5)
    return write("wtitle_%d.svg" % d, svg(330, 24, o))


# 0.5 stage 2 (the build spec, section 1.2, show/hide): each Dest sub-page has three views, LEVEL, WAVE and OUT, set by
# the header keys (dN_view, an enum_h). A view's panels carry when=dN_view:k. A panel with two conditions follows a
# key the engine derives (engine.c derive_view): the number fields of view OUT follow dN_outfmt (0 unless OUT, then the
# format + 1), the curve picture of view LEVEL follows dN_curvepic (0 unless LEVEL, then the curve + 1). Positions:
# boards F8 to F15 of set 15 (their tab bar and "of 13" do not apply). The window, VALUE, TRACE, the ON pad and the
# FREEZE pad show in all views. 0.5.7 (variant A of the mock-up, the owner 2026-12-09): a fourth view QUANT (quant_view);
# the header's stripes go and ROUTE moves 120 px left, the four view keys keep 118 x 48.
VIEWS = ("LEVEL", "WAVE", "OUT", "QUANT")
HDR_Y, ROUTE_X, ROUTE_W, VIEW_X, VIEW_W = 4, 290, 112, 410, 118     # ROUTE 290 x 112 (F8: 410), LEVEL from 410 (F8: 530)
ON_Y, ON_H, FRZ_Y, FRZ_H = 360, 150, 516, 97                        # F8: the ON pad over the FREEZE pad, 196 wide
KEYS_X, KEYS_Y, KEYS_H = 444, 430, 130                               # F8, F9: the CURVE and RATE keys
CURVE_W, RATE_W = 91, 88
PIC_X, PIC_Y, PIC_S = 1104, 416, 150                                 # the curve picture, right of +100 (F8)
CURVES = (-100, -50, -25, 0, 25, 50, 100)                            # = params.json dN_curve, engine.c CURVES
# View OUT, RANGE panel: the CLIP and SCALE keys above shorter MIN and MAX faders (the owner, O15; no board draws them).
# The keys are 90 x 80, at least the 84 x 80 of the Dest page's NRPN keys (the owner's touch rule, brief "Limits"), CLIP
# over MIN and SCALE over MAX. The faders keep their bottom (y 566) and lose 100 px at the top: 344 instead of 444.
MM_W, MM_H, MM_Y = 90, 80, 108
RNG_TOP, RNG_H = 222, 344
# View OUT, DESTINATION panel (F10, F14, F15): FORMAT 2 x 2 at x 442, y 424; Bend Range a stepper of two keys and a
# readout. 0.4.7 (the owner, S2.2 item 3: no margin after FORMAT, the right 20 % unused): the value control starts at
# x 700, after a margin of 47 px with a thin line in it, and fills the panel to x 1252 (13 px in from its right edge).
# The number fields: -10, -1, the number, +1, +10, keys 96 wide (0.4.6: 84) with 12 px gaps, the number 120 wide.
FMT2_CX, FMT2_CY = 442 + 105 + 1, 424 + 45                          # the kit's enum_h: cy is the centre of the first row
VAL_X0, VAL_X1, VAL_SEP = 700, 1252, 676                             # the value control, and the line between
NUM_KW, NUM_GAP = 96, 12
NUM_W = VAL_X1 - VAL_X0 - 4 * NUM_KW - 4 * NUM_GAP                   # 120
NUM_X = (("-10", "dn10", VAL_X0), ("-1", "prev", VAL_X0 + NUM_KW + NUM_GAP),
         ("+1", "next", VAL_X1 - 2 * NUM_KW - NUM_GAP), ("+10", "up10", VAL_X1 - NUM_KW))
NUM_CX = (VAL_X0 + VAL_X1) // 2                                     # 976, the readout between -1 (ends 904) and +1 (1048)
assert NUM_W == 120 and NUM_X[1][2] + NUM_KW + NUM_GAP == NUM_CX - NUM_W // 2, (NUM_W, NUM_X)
# The number's text size: 0.4.3's sizes again, now that the number has 120 px (0.4.6 had 34 and 18 in 60 px, and the
# CC number looked small on the device): 60 for CC, 50 for NRPN and the 14-bit MSB, 30 for the 14-bit LSB ("Auto 33").
NUM_T, NUM_T2, LSB_T = 60, 50, 30


def part(bank, i):
    """The banks= text of the i-th separate picture of one view on one sub-page. Kit patch 03 (when+banks) puts all the
    art of one when= and one banks= text into one mode picture, cropped to the union of its parts, and MPC keeps each in
    RAM. The left panel's titles and the bottom panel's lines of one view are far apart, so one picture would be most of
    the page. "Dest 1|Dest 1" names the same sub-page (banks_of() splits at "|") but is another text, so each part is a
    small picture of its own."""
    return "|".join([bank] * (i + 1))


def curve_pic(d, ci):
    """The picture of Curve CURVES[ci] in the colour of Dest d: the transfer curve y = expm1(k x) / expm1(k), k = 8 x
    Curve / 100 (engine.c, the law of the Curves table), on the window's ground, with the straight line dashed."""
    import math
    k = 8.0 * CURVES[ci] / 100.0
    m, sz = 14, PIC_S - 28
    pts = []
    for i in range(33):
        x = i / 32.0
        y = x if k == 0 else math.expm1(k * x) / math.expm1(k)
        pts.append("%.1f,%.1f" % (m + x * sz, PIC_S - m - y * sz))
    o = '<rect x="1.5" y="1.5" width="%d" height="%d" rx="10" fill="%s" stroke="#3A3F4D" stroke-width="3"/>' % (
        PIC_S - 3, PIC_S - 3, WIN)
    o += '<path d="M%d %dL%d %d" stroke="#5A6070" stroke-width="2" stroke-dasharray="5 5"/>' % (m, PIC_S - m, PIC_S - m, m)
    o += '<polyline points="%s" fill="none" stroke="%s" stroke-width="5" stroke-linejoin="round" stroke-linecap="round"/>' % (
        " ".join(pts), WAVE_FILL[d - 1])
    return write("curve_%d_%d.svg" % (d, ci), svg(PIC_S, PIC_S, o))


def freeze_pics(w, h):
    """The FREEZE pad of every Dest page (board F8, F11): white with FREEZE and "tap to hold"; held: yellow, pressed,
    with FROZEN and "tap to release" (the owner's names, 2026-12-07). One pair for the four destinations."""
    def pic(on):
        body = text((w - 10) / 2, 42, "FROZEN" if on else "FREEZE", 30, INK, "middle", 1)
        body += text((w - 10) / 2, 72, "tap to release" if on else "tap to hold", 14, INK, "middle", 0, italic=False)
        return svg(w, h, qbutton(w, h, YELLOW if on else WHITE, pressed=on, r=12, shadow=6, body=body))
    return write("freeze_off.svg", pic(False)), write("freeze_on.svg", pic(True))


def caption(name, w, h, parts):
    """A picture of baked text lines: parts are (x, y, text, size, colour, anchor, spacing, italic)."""
    return write(name, svg(w, h, "".join(text(*p) for p in parts)))


# 0.5.7 (the owner's decisions of 2026-12-09, variant A of the mock-up): Quantize and Quantize Span per destination
# (dN_quant, dN_qspan; Q13 and Q14 of each Dest bank) on a fourth view, QUANT. Two of its panels have two conditions, and
# they follow the two keys that the engine already derives for the other views (engine.c derive_view, no new parameter):
#   dN_outfmt  5 "Quant" (view QUANT, Format not Pitch Bend): the row without SEMI (dN_qkeys7), the hint "2 to 16";
#              6 "Quant-Bend" (view QUANT, Pitch Bend): the row with SEMI (dN_qkeys), "2 to 16, then SEMI", "SEMI: semitones"
#   dN_curvepic 8, 9 "Span-Min-Max", "Span-Full": the hint of the span; 10, 11 the same while SEMI is stored on a Format
#              that is not Pitch Bend (SEMI acts as Off there): then the hint "SEMI acts on BEND only" under the off-row
#              key, which shows "SEMI"
# The kit wants a row's option count to equal its parameter's, so each row is its own hidden option list.
QROW = ["OFF", "2", "3", "4", "8", "12", "16"]
QK_W = 86                                               # the QUANTIZE keys, 86 x 130 (the CURVE keys: 91 x 130)
OF_QUANT, CP_SPAN = 5, 8                                # = engine.c OUTFMT_QUANT, CP_SPAN
SPAN_HINTS = (("levels between", "MIN and MAX"), ("levels over", "the full range"))   # the owner's two hints, on 2 lines


def span_hint_art(name, w, lines2, size=13, dy=18):
    o = '<rect width="%d" height="%d" fill="%s"/>' % (w, 8 + dy * len(lines2), WHITE)
    for i, t in enumerate(lines2):
        o += text(w / 2, 4 + size + i * dy, t, size, INK, "middle", italic=False)
    return write(name, svg(w, 8 + dy * len(lines2), o))


def quant_view(lines, k, bank, when):
    """View QUANT. Bottom panel: the QUANTIZE row as the Steps page had it (OFF .. 16, SEMI only for Pitch Bend, the off-row
    key with its readout), keys of the CURVE row's height, the title and the owner's hint "the value moves in equal
    levels". Left panel: SPAN (MIN-MAX over FULL, the selected key's hint under them) over the LEVELS stepper (+ over the
    readout over -, "2 to 16", or "2 to 16, then SEMI" for Pitch Bend). The order: the rows, their off-row readouts, then
    the rest (see bank_steps)."""
    of = lambda i: "%s_outfmt:%d" % (k, OF_QUANT + i)
    cp = lambda i: "%s_curvepic:%d" % (k, CP_SPAN + i)
    cap = caption("cap_quant.svg", 838, 40, [(16, 32, "QUANTIZE", 16, CAP, "start", 1.5),
                                             (822, 32, "the value moves in equal levels", 14, INK, "end", 0, False)])
    lines.append(L("art", file=cap, x=430, y=360, w=838, h=40, when=when, banks=part(bank, 1)))
    q_off, q_on = seg_pics(QK_W, KEYS_H)
    cy = KEYS_Y + KEYS_H // 2
    keys, offs = [], []
    for i, key, opts in ((0, k + "_qkeys7", QROW), (1, k + "_qkeys", QROW + ["SEMI"])):
        n = len(opts) + 1
        keys.append(L("enum_h", cx=KEYS_X + (n * QK_W + (n - 1) * 2) // 2, cy=cy, label="", key=key,
                      options=",".join(opts) + ",", sw=QK_W, sh=KEYS_H, img=q_off, img_on=q_on, when=of(i), banks=bank))
        ox = KEYS_X + (n - 1) * (QK_W + 2)
        offs.append(L("readout", cx=ox + QK_W // 2 + 2, cy=cy + 2, w=QK_W - 8, h=44, label="", key=k + "_quant", box=0,
                      tsize=30, tcolor="FDFDFD", tweight="bold", when=key + ":Other", banks=bank))
    lines.extend(keys + offs)
    sx = KEYS_X + 7 * (QK_W + 2) + QK_W // 2            # the middle of the SEMI key, and of the off-row key without it
    semi = caption("cap_semi.svg", 200, 30, [(100, 22, "SEMI: semitones", 14, INK, "middle", 0, False)])
    lines.append(L("art", file=semi, x=sx - 100, y=572, w=200, h=30, when=of(1), banks=part(bank, 2)))
    semi_off = caption("cap_semi_off.svg", 200, 30, [(100, 22, "SEMI acts on BEND only", 14, INK, "middle", 0, False)])
    for i in (2, 3):
        lines.append(L("art", file=semi_off, x=sx - 100, y=572, w=200, h=30, when=cp(i), banks=part(bank, 2)))
    # left panel: SPAN over LEVELS
    capl = caption("cap_qleft.svg", 198, 290, [(16, 32, "SPAN", 16, CAP, "start", 1.5),
                                               (16, 270, "LEVELS", 16, CAP, "start", 1.5)])
    lines.append(L("art", file=capl, x=12, y=64, w=198, h=290, when=when, banks=part(bank, 0)))
    lines.append(L("art", file=write("sep_qleft.svg", svg(166, 2, '<rect width="166" height="2" fill="%s"/>' % GREY_LN)),
                   x=28, y=306, w=166, h=2, when=when, banks=part(bank, 3)))
    sp_off, sp_on = seg_pics(170, 64)
    lines.append(L("enum_v", cx=111, cy=112 + 65, label="", key=k + "_qspan", options="MIN-MAX,FULL", sw=170, sh=64,
                   img=sp_off, img_on=sp_on, when=when, banks=bank))
    for i, hl in enumerate(SPAN_HINTS):
        art = span_hint_art("qspan_hint_%d.svg" % i, 190, hl)
        for j in (i, i + 2):                            # with and without the SEMI hint
            lines.append(L("art", file=art, x=16, y=250, w=190, h=44, when=cp(j), banks=bank))
    b_off, b_on = button_pics(170, 72)
    lines.append(L("button", cx=111, cy=346 + 36, w=170, h=72, label="+", key=k + "_quant_next", img=b_off, img_on=b_on,
                   when=when, banks=bank))
    lines.append(L("readout", cx=111, cy=452, w=170, h=60, label="", key=k + "_quant", box=0, tsize=44, tcolor="15171C",
                   tweight="bold", when=when, banks=bank))
    lines.append(L("button", cx=111, cy=486 + 36, w=170, h=72, label="-", key=k + "_quant_prev", img=b_off, img_on=b_on,
                   when=when, banks=bank))
    for i, t in ((0, "2 to 16"), (1, "2 to 16, then SEMI")):
        lines.append(L("art", file=caption("cap_qrange_%d.svg" % i, 190, 26, [(95, 19, t, 13, INK, "middle", 0, False)]),
                       x=16, y=570, w=190, h=26, when=of(i), banks=part(bank, 4)))


def tab_dest(lines):
    """DEST: the Route sub-page (route_bank), then one Q-Link sub-page per destination ("Dest 1" .. "Dest 4"). Each Dest
    sub-page has four views (0.5 stage 2, 0.5.7): LEVEL (Center, Depth, the CURVE keys and the curve's picture), WAVE
    (Phase, Position, the RATE keys), OUT (Min and Max with CLIP and SCALE, and the DESTINATION panel of 0.4.3: Format and
    the number, or Bend Range for BEND) and QUANT (Quantize and Quantize Span, quant_view). The header keys LEVEL, WAVE,
    OUT and QUANT switch the view, ROUTE shows the Route sub-page (kit patch 05, subpage=0). The window, VALUE, TRACE, the
    ON pad and the FREEZE pad show in all views. The On pad and the wave bars take the destination's colour (the owner,
    2026-12-06). One Q-Link bank serves the four views (the owner, 2026-12-07 and 2026-12-09): Center, Depth, Curve, On;
    Phase, Position, Rate, Freeze; Min, Max, Min/Max Mode; Quantize, Quantize Span."""
    body = ""
    lines.append("[tab DEST]")
    lines.append("art file=@DEST")
    route_bank(lines)
    # static art common to the four sub-pages and the three views: the frames of the left and the bottom panel, the
    # window and its lines, VALUE and TRACE. The panel titles and captions belong to a view (when= art below). The header
    # (the band with the title, stripes, logo and rule) is each sub-page's own picture (dest_band).
    body += panel(12, 64, 198, 554, WHITE, INK)
    body += panel(222, 64, 1046, 284, "#1B1F2B", "#1B1F2B", 3, 14)
    body += panel(OW_X, OW_Y, OW_W, OW_H, WIN, WHITE, 4, 14)        # the output window: a 4 px white border
    # the dashed line at 50 %. 0.4.7: the fixed lines at 0 and 100 % and their MAX and MIN words are gone (they did not
    # move with the MAX slider, the owner's S2.2 item 5); the live MIN and MAX lines (0.4.9: the edge marks of range_mark_strip) took their place.
    body += '<path d="M%d %gH%d" stroke="#3A3F4D" stroke-width="1.5" stroke-dasharray="8 8"/>' % (OW_X + 12, OW_Y + 132.5, OW_X + OW_W - 12)
    body += text(1040, 96, "VALUE", 16, YELLOW, spacing=1.5) + text(1040, 196, "TRACE", 16, YELLOW, spacing=1.5)
    body += panel(430, 360, 838, 258, WHITE, INK)
    vstrip = glyph_strip("glyph_dest.png", 18, 48, 31)
    seg_off, seg_on = seg_pics(105, 91)
    tr_off, tr_on = seg_pics(212, 40)
    cv_off, cv_on = seg_pics(CURVE_W, KEYS_H)
    rt_off, rt_on = seg_pics(RATE_W, KEYS_H)
    mm_off, mm_on = seg_pics(MM_W, MM_H)
    vk_off, vk_on = seg_pics(VIEW_W, 48)       # 0.4.7: the 3 px shadow of every option segment (skin.css centres on it)
    rk_off, rk_on = big_button_pics(ROUTE_W, 48)
    cc_off, cc_on = big_button_pics(84, 150)
    nr_off, nr_on = big_button_pics(84, 80)
    bk_off, bk_on = big_button_pics(120, 140)
    fr_off, fr_on = freeze_pics(196, FRZ_H)
    # the captions of each view (the owner's names LEVEL, WAVE, OUT, RANGE and the hint lines, 2026-12-07)
    def left(name, title, a, b, y=112):
        return caption(name, 198, y - 50, [(16, 32, title, 16, CAP, "start", 1.5), (50, y - 64, a, 14, INK, "middle", 1, False),
                                           (148, y - 64, b, 14, INK, "middle", 1, False)])
    cap_left = (left("cap_level.svg", "LEVEL", "CENTER", "DEPTH"), left("cap_wave.svg", "WAVE", "PHASE", "POSITION"),
                left("cap_range.svg", "RANGE", "MIN", "MAX", RNG_TOP - 10))
    def top(name, title, hint):
        return caption(name, 838, 40, [(16, 32, title, 16, CAP, "start", 1.5), (822, 32, hint, 14, INK, "end", 0, False)])
    cap_top = (top("cap_curve.svg", "CURVE", "bends the value on its way out"),
               top("cap_rate.svg", "RATE", "this destination's speed, times the LFO rate"),
               caption("cap_dest.svg", 240, 58, [(16, 32, "DESTINATION", 16, CAP, "start", 1.5),
                                                 (118, 52, "FORMAT", 13, INK, "middle", 1, False)]))
    cap_low = (caption("cap_curve_low.svg", 838, 30, [(338, 22, "log · linear · exp", 15, INK, "middle", 1, False)]),
               caption("cap_rate_low.svg", 838, 30, [(16, 22, "slower", 15, INK, "start", 1, False),
                                                      (822, 22, "faster", 15, INK, "end", 1, False)]))
    # the labels of the controls inside the DESTINATION panel: black and upright, as FORMAT (0.4.7, the owner's S2.2 item
    # 4: red is for the titles of a panel or a group only, such as DESTINATION)
    cap_cc = caption("cap_cc.svg", 200, 22, [(0, 17, "CC NUMBER", 14, INK, "start", 1, False)])
    cap_nr = caption("cap_nrpn.svg", 200, 128, [(0, 14, "NRPN MSB", 14, INK, "start", 1, False),
                                                (0, 124, "NRPN LSB", 14, INK, "start", 1, False)])
    cap_14 = caption("cap_cc14.svg", 420, 128, [(0, 14, "CC MSB", 14, INK, "start", 1, False),
                                                (0, 124, "CC LSB  (AUTO = MSB + 32)", 14, INK, "start", 1, False)])
    cap_pb = caption("cap_bend.svg", VAL_X1 - VAL_X0, 190, [
        (0, 17, "BEND RANGE", 14, INK, "start", 1, False),
        (VAL_X1 - VAL_X0, 17, "1 to 24 semitones", 13, INK, "end", 0, False),
        (NUM_CX - VAL_X0, 126, "semitones", 14, INK, "middle", 0, False),
        (0, 190 - 6, "set the same range on the synth", 14, INK, "start", 0, False)])
    sep = write("sep_dest.svg", svg(2, 200, '<rect width="2" height="200" fill="%s"/>' % GREY_LN))
    fader_bi = bipolar_fader()               # Depth and Position: 0 at the middle (S2.2 item 9)
    rstrip = range_mark_strip()              # the live MIN and MAX edge marks (S2.2 item 5, 0.4.9)
    held = write("held.svg", svg(64, 22, '<rect x="0" y="0" width="64" height="22" rx="4" fill="%s"/>' % YELLOW +
                                 text(32, 16, "HELD", 13, INK, "middle", 1.5, italic=False)))
    for d in range(1, 5):
        k, bank = "d%d" % d, "Dest %d" % d
        strip = col_strip(d)
        pad_off, pad_on = on_pad_pics(196, ON_H, d)
        vw = lambda v: "%s_view:%d" % (k, v)
        # the sub-page's own baked parts: the header band and the window title, in its colour
        lines.append(L("art", file=dest_band(d), x=0, y=0, w=1280, h=57, banks=bank))
        lines.append(L("button", cx=ROUTE_X + ROUTE_W // 2, cy=HDR_Y + 24, w=ROUTE_W, h=48, label="ROUTE", key="route_go",
                       img=rk_off, img_on=rk_on, banks=bank, subpage=0))
        nv = len(VIEWS)
        lines.append(L("enum_h", cx=VIEW_X + (nv * VIEW_W + 2 * (nv - 1)) // 2, cy=HDR_Y + 24, label="", key=k + "_view",
                       options=",".join(VIEWS), sw=VIEW_W, sh=48, img=vk_off, img_on=vk_on, banks=bank))
        lines.append(L("art", file=window_title(d), x=OW_X + 16, y=OW_Y + 20, w=330, h=24, banks=bank))
        # all views: the window's 64 columns, the value, Trace, the HELD mark, the ON pad over the FREEZE pad
        for c in range(TCOL):
            lines.append(L("meter", cx=COL_X0 + COLW * c + COLW // 2, cy=OW_Y + OW_H // 2, w=COLW, h=COLH,
                           key="%s_t%02d" % (k, c + 1), strip=strip, frames=TFRAMES, banks=bank))
        # the live MIN and MAX edge marks over the bars: meters bound to dN_min and dN_max themselves (no new parameter),
        # 0.5.4: one per value, MIN at the left edge of the window and MAX at the right edge (MARK_XK)
        for key in ("min", "max"):
            for x in MARK_XK[key]:
                lines.append(L("meter", cx=x + MARK_W // 2, cy=OW_Y + LINE_Y0 + LINE_H // 2, w=MARK_W,
                               h=LINE_H, key="%s_%s" % (k, key), strip=rstrip, frames=LINE_FR, banks=bank))
        text_cells(lines, k + "_vc%02d", NCELL_V, 1040 + 214, 128 + 22, 18, 48, vstrip, banks=bank)
        lines.append(L("enum_v", cx=1040 + 106, cy=206 + 62, label="", key="trace", options="LIVE,PAUSE,OFF", sw=212, sh=40,
                       img=tr_off, img_on=tr_on, banks=bank))
        lines.append(L("art", file=held, x=600, y=OW_Y + 20, w=64, h=22, when=k + "_freeze:1", banks=bank))
        lines.append(L("toggle", cx=222 + 98, cy=ON_Y + ON_H // 2, w=196, h=ON_H, label="ON", key=k + "_on", ns=0,
                       img=pad_off, img_on=pad_on, banks=bank))
        lines.append(L("toggle", cx=222 + 98, cy=FRZ_Y + FRZ_H // 2, w=196, h=FRZ_H, label="FREEZE", key=k + "_freeze", ns=0,
                       img=fr_off, img_on=fr_on, banks=bank))
        # view LEVEL: Center and Depth (track 444, thumb 62), the CURVE keys and the picture of the curve
        lines.append(L("art", file=cap_left[0], x=12, y=64, w=198, h=62, when=vw(0), banks=part(bank, 0)))
        lines.append(L("art", file=cap_top[0], x=430, y=360, w=838, h=40, when=vw(0), banks=part(bank, 1)))
        lines.append(L("art", file=cap_low[0], x=430, y=572, w=838, h=30, when=vw(0), banks=part(bank, 2)))
        for key, x in (("center", 30), ("depth", 128)):
            bi = dict(strip=fader_bi, frames=FADER_FRAMES) if key in BIPOLAR else {}
            lines.append(L("slider_v", cx=x + 32, cy=122 + 222, w=64, h=444, label=key.upper(), key="%s_%s" % (k, key), ns=0,
                           vs=26, bw=96, **bi, when=vw(0), banks=bank))
        lines.append(L("enum_h", cx=KEYS_X + (7 * CURVE_W + 12) // 2, cy=KEYS_Y + KEYS_H // 2, label="", key=k + "_curve",
                       options=",".join("%+d" % c if c else "0" for c in CURVES), sw=CURVE_W, sh=KEYS_H, img=cv_off,
                       img_on=cv_on, when=vw(0), banks=bank))
        for ci in range(len(CURVES)):
            lines.append(L("art", file=curve_pic(d, ci), x=PIC_X, y=PIC_Y, w=PIC_S, h=PIC_S, when="%s_curvepic:%d" % (k, ci + 1),
                           banks=bank))
        # view WAVE: Phase and Position, the RATE keys
        lines.append(L("art", file=cap_left[1], x=12, y=64, w=198, h=62, when=vw(1), banks=part(bank, 0)))
        lines.append(L("art", file=cap_top[1], x=430, y=360, w=838, h=40, when=vw(1), banks=part(bank, 1)))
        lines.append(L("art", file=cap_low[1], x=430, y=572, w=838, h=30, when=vw(1), banks=part(bank, 2)))
        for key, lab, x in (("phase", "PHASE", 30), ("pos", "POSITION", 128)):
            bi = dict(strip=fader_bi, frames=FADER_FRAMES) if key in BIPOLAR else {}
            lines.append(L("slider_v", cx=x + 32, cy=122 + 222, w=64, h=444, label=lab, key="%s_%s" % (k, key), ns=0,
                           vs=26, bw=96, **bi, when=vw(1), banks=bank))
        lines.append(L("enum_h", cx=KEYS_X + (9 * RATE_W + 16) // 2, cy=KEYS_Y + KEYS_H // 2, label="", key=k + "_rate",
                       options="x1/4,x1/3,x1/2,x2/3,x1,x3/2,x2,x3,x4", sw=RATE_W, sh=KEYS_H, img=rt_off, img_on=rt_on,
                       when=vw(1), banks=bank))
        # view OUT: RANGE (CLIP and SCALE over shorter Min and Max faders), DESTINATION (Format, the number, Bend Range)
        lines.append(L("art", file=cap_left[2], x=12, y=64, w=198, h=RNG_TOP - 10 - 50, when=vw(2), banks=part(bank, 0)))
        lines.append(L("enum_h", cx=111, cy=MM_Y + MM_H // 2, label="", key=k + "_mmode", options="CLIP,SCALE", sw=MM_W,
                       sh=MM_H, img=mm_off, img_on=mm_on, when=vw(2), banks=bank))
        for key, x in (("min", 30), ("max", 128)):
            lines.append(L("slider_v", cx=x + 32, cy=RNG_TOP + RNG_H // 2, w=64, h=RNG_H, label=key.upper(),
                           key="%s_%s" % (k, key), ns=0, vs=26, bw=96, when=vw(2), banks=bank))
        lines.append(L("art", file=cap_top[2], x=430, y=360, w=240, h=58, when=vw(2), banks=part(bank, 1)))
        lines.append(L("enum_h", cx=FMT2_CX, cy=FMT2_CY, label="", key=k + "_format", options="7-BIT,14-BIT,NRPN,BEND",
                       sw=105, sh=91, rows=2, img=seg_off, img_on=seg_on, when=vw(2), banks=bank))
        lines.append(L("art", file=sep, x=VAL_SEP - 1, y=404, w=2, h=200, when=vw(2), banks=part(bank, 3)))
        when = "%s_outfmt:1" % k                 # 7-bit CC: one field of tall buttons
        lines.append(L("art", file=cap_cc, x=VAL_X0, y=414, w=200, h=22, when=when, banks=bank))
        for lab, suf, x in NUM_X:
            lines.append(L("button", cx=x + NUM_KW // 2, cy=440 + 75, w=NUM_KW, h=150, label=lab, key="%s_cc_%s" % (k, suf),
                           img=cc_off, img_on=cc_on, when=when, banks=bank))
        lines.append(L("readout", cx=NUM_CX, cy=440 + 75, w=NUM_W, h=150, label="", key=k + "_cc", box=0, tsize=NUM_T,
                       tcolor="15171C", tweight="bold", when=when, banks=bank))
        when = "%s_outfmt:2" % k                 # 14-bit CC: the MSB controller over the LSB controller
        lines.append(L("art", file=cap_14, x=VAL_X0, y=398, w=420, h=128, when=when, banks=bank))
        for part_, y, tsz in (("cc", 418, NUM_T2), ("cc_lsb", 528, LSB_T)):
            for lab, suf, x in NUM_X:
                lines.append(L("button", cx=x + NUM_KW // 2, cy=y + 40, w=NUM_KW, h=80, label=lab, key="%s_%s_%s" % (k, part_, suf),
                               img=nr_off, img_on=nr_on, when=when, banks=bank))
            lines.append(L("readout", cx=NUM_CX, cy=y + 40, w=NUM_W, h=80, label="", key="%s_%s" % (k, part_), box=0,
                           tsize=tsz, tcolor="15171C", tweight="bold", when=when, banks=bank))
        when = "%s_outfmt:3" % k                 # NRPN: MSB over LSB
        lines.append(L("art", file=cap_nr, x=VAL_X0, y=398, w=200, h=128, when=when, banks=bank))
        for part_, y in (("msb", 418), ("lsb", 528)):
            for lab, suf, x in NUM_X:
                lines.append(L("button", cx=x + NUM_KW // 2, cy=y + 40, w=NUM_KW, h=80, label=lab, key="%s_nrpn_%s_%s" % (k, part_, suf),
                               img=nr_off, img_on=nr_on, when=when, banks=bank))
            lines.append(L("readout", cx=NUM_CX, cy=y + 40, w=NUM_W, h=80, label="", key="%s_nrpn_%s" % (k, part_), box=0,
                           tsize=NUM_T2, tcolor="15171C", tweight="bold", when=when, banks=bank))
        when = "%s_outfmt:4" % k                 # BEND: Bend Range, buttons and a readout (a stepper under when= loses
        lines.append(L("art", file=cap_pb, x=VAL_X0, y=414, w=VAL_X1 - VAL_X0, h=190, when=when, banks=bank))   # arrows, U 73)
        for lab, suf, x in (("-", "prev", VAL_X0), ("+", "next", VAL_X1 - 120)):
            lines.append(L("button", cx=x + 60, cy=440 + 70, w=120, h=140, label=lab, key="%s_bend_%s" % (k, suf),
                           img=bk_off, img_on=bk_on, when=when, banks=bank))
        lines.append(L("readout", cx=NUM_CX, cy=500, w=200, h=60, label="", key=k + "_bend", box=0, tsize=60, tcolor="15171C",
                       tweight="bold", when=when, banks=bank))
        quant_view(lines, k, bank, vw(3))                # 0.5.7: view QUANT
    # the sub-pages in order: Route (sub-page 0), Dest 1 to 4. Route: the 16 pads, a column per lane, D1 to D4 from the
    # top; "follow_host" (kit patch 01): a turn past the middle of the knob switches the pad
    lines.append('qlinks "Route" = %s' % ",".join("d%d_lane_%s" % (d, ln) for ln in LANES for d in range(1, 5)))
    for d in range(1, 5):   # the owner's bank (2026-12-07), one for all four views: Q1-4, Q5-8, Q9-11 (a column each), and
        # (0.5.7, the owner 2026-12-09) Q13 Quantize, Q14 Quantize Span; Q12, Q15 and Q16 empty
        lines.append('qlinks "Dest %d" = %s' % (d, ",".join(["d%d_%s" % (d, p) for p in DEST_BANK] + ["-"] +
                                                            ["d%d_%s" % (d, p) for p in DEST_BANK2])))
    path = write("page_dest.svg", page(body))
    lines[lines.index("art file=@DEST")] = "art file=%s" % path


DEST_BANK = ("center", "depth", "curve", "on", "phase", "pos", "rate", "freeze", "min", "max", "mmode")
DEST_BANK2 = ("quant", "qspan")  # 0.5.7: Q13 and Q14
BIPOLAR = ("depth", "pos")      # the faders of -100 .. 100 % (params.json): 0 at the middle


# ---------------------------------------------------------------- the TRIG tab (0.5.8, stage 4)

# The build spec of 2026-12-10 and boards F6 (Trigger) and F7 (Timing) of set 15. The header follows the LFO tab (the
# owner, P5): two page keys TRIGGER and TIMING on trig_go (kit patch 05, subpage=0 and 1), the stripes, the boxed logo.
# The lists TRIGGER MODE and CYCLE RESET are enum_v rows with a picture of their own per row (kit patch 11: "@" in the
# file name is the option's index), the name and the hint in the picture. Texts: the boards' (the owner, T1), less
# CHANNEL, "Any" and the "Now:" lines. No when= tests a key that the engine derives (MIDI Learn first).
TRIG_PAGES = ("Trigger", "Timing")
TRIG_QLINKS = {"Trigger": "-", "Timing": "delay,fade"}          # the owner, P1
TM_ROWS = (("FREE", "notes do nothing. RESET still restarts the cycle"), ("RETRIG", "a trigger restarts the cycle"),
           ("HOLD", "a trigger holds the value until the next trigger"),
           ("ONE-SHOT", "a trigger plays the cycle once and holds the end"), ("HALF", "like One-shot, half a cycle"))
CR_ROWS = (("OFF", "the song does not reset the cycle"), ("PLAY START", "each play starts the cycle at 0"),
           ("EVERY N BARS", "the cycle restarts every N bars"))
NOTE_KEYS = ("EACH NOTE", "FIRST NOTE", "ONE NOTE")
NK_X, NK_Y, NK_W, NK_H = 628, 104, 206, 86                      # the NOTES keys (screen coordinates), the touch limit
TN_KW, TN_KH, TN_RW, TN_Y = 112, 94, 140, 234                   # TRIGGER NOTE: keys, readout, top of the keys
FADE_FRAMES = 21                                                # FADE's strip: frame k at the value -10 + k (kit patch 12)


def dashed(x, y, w, h):
    return '<rect x="%g" y="%g" width="%g" height="%g" rx="10" fill="none" stroke="%s" stroke-width="2" ' \
           'stroke-dasharray="6 5"/>' % (x + 1, y + 1, w - 2, h - 2, INK)


def trig_band():
    """The header of the TRIG tab (screen y 0 .. 57), as lfo_band with two page keys."""
    x1 = PK_X + 2 * PK_W + PK_GAP + 22
    o = stripes(x1, 18, PLATE[0] - 16 - x1, 24, bar=14, gap=10)
    o += '<rect x="%g" y="%g" width="%g" height="%g" rx="10" fill="%s" stroke="%s" stroke-width="3"/>' % (
        PLATE[0] + 1.5, PLATE[1] + 1.5, PLATE[2] - 3, PLATE[3] - 3, CREAM, INK)
    lg, _ = logo_centred(PLATE[0] + PLATE[2] / 2, PLATE[1] + PLATE[3] / 2, 22)
    return o + lg + '<rect y="54" width="1280" height="3" fill="%s"/>' % INK


def list_rows(name, rows, w, h, size, hint_x):
    """The pictures of a list's rows: white with ink text, or lit (blue, pressed, white text). One file per row and
    state, art/<name>_<i>.svg and _<i>_on.svg; the layout names them with "@" (kit patch 11)."""
    for i, (cap, hint) in enumerate(rows):
        for on in (False, True):
            d = 4 if on else 0
            body = text(20 + d, h / 2 + size * 0.36 + d - 2, cap, size, WHITE if on else INK)
            body += text(hint_x + d, h / 2 + 5 + d - 2, hint, 14.5, WHITE if on else INK, italic=False)
            write("%s_%d%s.svg" % (name, i, "_on" if on else ""), svg(w, h, qbutton(w, h, BLUE if on else WHITE, pressed=on)
                                                                        + body))
    return "%s/%s_@.svg" % (REL, name), "%s/%s_@_on.svg" % (REL, name)


def key_pics(name, w, h, cap, size, fill=WHITE, fill_on=BLUE, ink=INK, ink_on=WHITE):
    """A key with its label baked: off and pressed"""
    def pic(on):
        d = 4 if on else 0
        return svg(w, h, qbutton(w, h, fill_on if on else fill, pressed=on, r=12, shadow=4) +
                   text(w / 2 - 2 + d, h / 2 + size * 0.36 - 2 + d, cap, size, ink_on if on else ink, "middle"))
    return write("%s.svg" % name, pic(False)), write("%s_on.svg" % name, pic(True))


def bipolar_hslider(w=604, h=44, frames=FADE_FRAMES):
    """FADE: a horizontal slider whose 0 is at its middle (left fades in, right fades out), drawn as the kit draws its
    slider (html_art.py slider_parts: the well, a 6 px fill, a thumb of h - 8 at 4 px from the ends, skin.css), with
    an ink mark at the middle and the red fill from the middle to the thumb (as bipolar_fader). The kit's own strip of
    this size has 128 frames (13.6 MB decoded); this one has FADE_FRAMES (2.2 MB), which kit patch 12 keeps."""
    pad, th = 4, h - 8
    mid = pad + round(0.5 * (w - 2 * pad - th)) + th // 2
    o = ""
    for k in range(frames):
        t = k / (frames - 1)
        tx = pad + round(t * (w - 2 * pad - th))
        c = tx + th // 2
        f = '<rect x="0" y="0" width="%d" height="%d" rx="%g" fill="#E4D8C3" stroke="%s" stroke-width="2.5"/>' % (w, h, h / 2, INK)
        f += '<rect x="%d" y="%g" width="%d" height="6" rx="3" fill="%s"/>' % (min(c, mid), h / 2 - 3, abs(c - mid), RED)
        f += '<rect x="%g" y="9" width="3" height="%d" rx="1.5" fill="%s"/>' % (mid - 1.5, h - 18, INK)   # the off mark
        f += '<circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="3.5"/>' % (tx + th / 2, h / 2, th / 2, YELLOW, INK)
        o += '<svg x="0" y="%d" width="%d" height="%d" overflow="hidden">%s</svg>' % (k * h, w, h, f)
    return write("slider_bi_%dx%d.svg" % (w, h), svg(w, h * frames, o))


def small_art(lines, name, w, h, body, x, y, bank, when):
    lines.append(L("art", file=write(name, svg(w, h, body)), x=x, y=y, w=w, h=h, banks=bank, when=when))


def bank_trigger(lines):
    """F6: TRIGGER MODE (5 rows, REPEATS under them for ONE-SHOT), NOTES (3 keys, grey in FREE; TRIGGER NOTE for ONE
    NOTE), RESET QUANTIZE (4 keys), TRY IT (a RESET key)."""
    bank = "Trigger"
    o = panel(12, 64, 590, 554, WHITE) + text(28, 92, "TRIGGER MODE", 16, CAP, spacing=1.5)
    o += panel(614, 64, 654, 284, WHITE) + text(630, 92, "NOTES", 16, CAP, spacing=1.5)
    o += text(1252, 90, "which notes trigger", 14, HINT, "end", italic=False)
    o += panel(614, 360, 456, 258, WHITE) + text(630, 388, "RESET QUANTIZE", 16, CAP, spacing=1.5)
    o += text(630, 540, "A trigger waits for the next 1/16, beat or bar.", 14.5, HINT, italic=False)
    o += text(630, 564, "Off: the trigger acts at once.", 14.5, HINT, italic=False)
    o += panel(1078, 360, 190, 258, WHITE) + text(1094, 388, "TRY IT", 16, CAP, spacing=1.5)
    o += text(1094, 540, "one trigger now", 14.5, HINT, italic=False) + text(1094, 564, "works in each mode", 14.5, HINT,
                                                                             italic=False)
    lines.append(L("art", file=write("page_trigger.svg", svg(1280, 570, '<rect width="1280" height="570" fill="%s"/><g transform="translate(0 -58)">%s</g>' % (CREAM, o))),
                   x=0, y=58, w=1280, h=570, banks=bank))
    # TRIGGER MODE: the rows (kit patch 11), labels in the pictures
    r_off, r_on = list_rows("trow", TM_ROWS, 564, 84, 26, 180)
    lines.append(L("enum_v", cx=25 + 282, cy=102 + (5 * 86) // 2, label="", key="retrig", options=",,,,", sw=564, sh=84,
                   img=r_off, img_on=r_on, banks=bank))
    # REPEATS (ONE-SHOT): a dashed box, the - and + keys and the readout (U 73)
    small_art(lines, "box_repeats.svg", 564, 74, '<rect width="564" height="74" fill="%s"/>' % WHITE + dashed(0, 0, 564, 74)
              + text(16, 30, "REPEATS", 16, CAP, spacing=1.5)
              + text(16, 54, "One-shot plays this many cycles · 1 to 16", 13.5, HINT, italic=False), 25, 536, bank, "retrig:3")
    b_off, b_on = button_pics(76, 64)
    wh = dict(banks=bank, when="retrig:3")
    lines.append(L("button", cx=358 + 38, cy=541 + 32, w=76, h=64, label="-", key="repeats_prev", img=b_off, img_on=b_on, **wh))
    lines.append(L("readout", cx=469, cy=541 + 32, w=70, h=50, label="", key="repeats", box=0, tsize=32, tcolor="15171C",
                   tweight="bold", **wh))
    lines.append(L("button", cx=504 + 38, cy=541 + 32, w=76, h=64, label="+", key="repeats_next", img=b_off, img_on=b_on, **wh))
    # NOTES: the live keys, and in FREE over them the grey picture (a display-only meter on top: it takes the taps, as
    # the RESET flash did on the device, 2026-11-23). One live row, not a when= copy for each of the 4 other modes
    # (1.7 MB of pictures).
    n_off, n_on = seg_pics(NK_W, NK_H)
    ncx, ncy = NK_X + (3 * NK_W + 4) // 2, NK_Y + NK_H // 2
    lines.append(L("enum_h", cx=ncx, cy=ncy, label="", key="trig_notes", options=",".join(NOTE_KEYS), sw=NK_W, sh=NK_H,
                   img=n_off, img_on=n_on, banks=bank))
    g = '<rect width="654" height="284" fill="%s"/>' % CREAM
    g += panel(0, 0, 654, 284, GREY_BG, GREY_LN) + text(16, 28, "NOTES", 16, GREY_TX, spacing=1.5)
    g += text(638, 26, "Free ignores notes", 14, GREY_TX, "end", italic=False)
    small_art(lines, "grey_notes.svg", 654, 284, g, 614, 64, bank, "retrig:0")
    strip, rw = grey_seg_strip("trig_notes", list(NOTE_KEYS), NK_W, NK_H)
    lines.append(L("meter", cx=ncx, cy=ncy, w=rw, h=NK_H, key="trig_notes", strip=strip, frames=3, banks=bank, when="retrig:0"))
    # TRIGGER NOTE (ONE NOTE): -10, -1, the readout, +1, +10 over the width of TRIGGER NOTE and CHANNEL on the board
    small_art(lines, "box_trig_note.svg", 634, 138, '<rect width="634" height="138" fill="%s"/>' % WHITE + dashed(0, 0, 634, 138)
              + text(14, 26, "TRIGGER NOTE", 15, CAP, spacing=1.5), 624, 200, bank, "trig_notes:2")
    wh = dict(banks=bank, when="trig_notes:2")
    rcx = 624 + 634 // 2
    kx = (rcx - TN_RW // 2 - 4 - 2 * TN_KW - 4, rcx - TN_RW // 2 - 4 - TN_KW, rcx + TN_RW // 2 + 4,
          rcx + TN_RW // 2 + 4 + TN_KW + 4)
    for x, (lab, key) in zip(kx, (("-10", "dn10"), ("-1", "prev"), ("+1", "next"), ("+10", "up10"))):
        off, on = key_pics("tn_%s" % key, TN_KW, TN_KH, lab, 24)
        lines.append(L("button", cx=x + TN_KW // 2, cy=TN_Y + TN_KH // 2, w=TN_KW, h=TN_KH, label="",
                       key="trig_note_" + key, img=off, img_on=on, **wh))
    lines.append(L("readout", cx=rcx, cy=TN_Y + TN_KH // 2, w=TN_RW - 8, h=56, label="", key="trig_note", box=0, tsize=40,
                   tcolor="15171C", tweight="bold", **wh))
    # RESET QUANTIZE: 4 keys
    q_off, q_on = seg_pics(106, 104)
    lines.append(L("enum_h", cx=628 + (4 * 106 + 6) // 2, cy=404 + 52, label="", key="reset_quant", options="OFF,1/16,BEAT,BAR",
                   sw=106, sh=104, img=q_off, img_on=q_on, banks=bank))
    # TRY IT: a RESET key on the Reset parameter (index 7), as PHASE RESET of the LFO tab
    off, on = key_pics("try_reset", 176, 96, "RESET", 32, RED, RED_DK, WHITE, WHITE)
    lines.append(L("button", cx=1085 + 88, cy=404 + 48, w=176, h=96, label="", key="reset", img=off, img_on=on, banks=bank))


def trig_picture(w, h):
    """The static picture of the Timing page (F7, smaller): a trigger, the Delay at Center, the wave fading in, then at full
    depth; DELAY and FADE IN under it."""
    import math
    o = window(0, 0, w, h)
    x0, x1, xd, xf = 22, w - 18, 22 + (w - 40) * 0.2, 22 + (w - 40) * 0.6
    cy, amp = h / 2 + 8, (h - 64) / 2
    o += '<rect x="%g" y="18" width="4" height="%g" fill="%s"/>' % (x0, h - 30, RED)
    o += text(x0 + 10, 30, "TRIGGER", 13, WHITE, spacing=1.5)
    o += '<line x1="%g" y1="%g" x2="%g" y2="%g" stroke="%s" stroke-width="2" stroke-dasharray="6 5"/>' % (x0, cy, x1, cy, BLUE)
    for xm in (xd, xf):
        o += '<line x1="%g" y1="18" x2="%g" y2="%g" stroke="#8A8A8A" stroke-width="1.5" stroke-dasharray="4 4"/>' % (xm, xm, h - 14)
    x = x0 + 4
    while x < x1:
        if x < xd:
            v = 0
        else:
            f = min(1.0, (x - xd) / (xf - xd))
            v = f * math.sin(2 * math.pi * (x - xd) / ((x1 - xd) / 2.6))
        o += '<rect x="%.1f" y="%.1f" width="6" height="4" fill="%s"/>' % (x, cy - v * amp - 2, YELLOW)
        x += 7
    o += '<rect x="%g" y="%g" width="%g" height="3" fill="#7EA2FF"/>' % (x0 + 4, h - 14, xd - x0 - 6)
    o += '<rect x="%g" y="%g" width="%g" height="3" fill="%s"/>' % (xd + 2, h - 14, xf - xd - 4, WHITE)
    o += text((x0 + xd) / 2, h - 20, "DELAY", 12, "#7EA2FF", "middle", 1.5)
    o += text((xd + xf) / 2, h - 20, "FADE IN", 12, WHITE, "middle", 1.5)
    return o


def bank_timing(lines):
    """F7: DELAY (a slider, its value under it, and the keys WAIT and RUN), the picture (its text follows Sync), FADE (a
    bipolar slider), CYCLE RESET (3 rows, BARS under them for EVERY N BARS). The DELAY panel holds the two new keys:
    it grows to y 296, the picture shrinks to y 304 .. 446 (the spec: keys at least the size of the NOTES keys)."""
    bank = "Timing"
    PY, PH = 304, 142                                               # the picture
    o = panel(12, 64, 620, 232, WHITE) + text(28, 92, "DELAY", 16, CAP, spacing=1.5)
    o += text(616, 90, "the wave waits this long after a trigger", 14, HINT, "end", italic=False)
    o += '<g transform="translate(12 %d)">%s</g>' % (PY, trig_picture(620, PH))
    o += panel(12, 454, 620, 164, WHITE) + text(28, 482, "FADE", 16, CAP, spacing=1.5)
    for x, lab, a in ((29, "FADE IN", "start"), (322, "OFF", "middle"), (615, "FADE OUT", "end")):
        o += text(x, 506, lab, 12.5, INK, a, 1.5, italic=False)
    o += panel(644, 64, 624, 554, WHITE) + text(660, 92, "CYCLE RESET", 16, CAP, spacing=1.5)
    lines.append(L("art", file=write("page_timing.svg", svg(1280, 570, '<rect width="1280" height="570" fill="%s"/><g transform="translate(0 -58)">%s</g>' % (CREAM, o))),
                   x=0, y=58, w=1280, h=570, banks=bank))
    # DELAY: the slider of SKEW's size (its strip is shared: no new memory), its value under it
    lines.append(L("slider_h", cx=322, cy=126, w=604, h=44, label="DELAY", key="delay", ns=0, vs=22, bw=604, banks=bank))
    d_off, d_on = seg_pics(NK_W, NK_H)
    lines.append(L("enum_h", cx=28 + (2 * NK_W + 2) // 2, cy=196 + NK_H // 2, label="", key="delay_mode", options="WAIT,RUN",
                   sw=NK_W, sh=NK_H, img=d_off, img_on=d_on, banks=bank))
    for m, (a, b) in enumerate((("the wave starts", "after the delay"), ("the wave runs silent", "during the delay"))):
        small_art(lines, "hint_delay_%d.svg" % m, 146, 60, '<rect width="146" height="60" fill="%s"/>' % WHITE
                  + text(0, 24, a, 14.5, HINT, italic=False) + text(0, 46, b, 14.5, HINT, italic=False), 452, 208, bank,
                  "delay_mode:%d" % m)
    # the picture's text: TEMPO counts in beats, FREE in seconds
    for m, unit in enumerate(("TEMPO", "FREE")):
        t = "SYNC %s: DELAY AND FADE COUNT IN %s" % (unit, "BEATS" if m == 0 else "SECONDS")
        small_art(lines, "pic_sync_%d.svg" % m, 380, 24, '<rect width="380" height="24" fill="%s"/>' % WIN
                  + text(380, 17, t, 12.5, "#7EA2FF", "end", 1, italic=False), 226, PY + 12, bank, "sync:%d" % m)
    # FADE: bipolar, its value under it
    lines.append(L("slider_h", cx=322, cy=536, w=604, h=44, label="FADE", key="fade", ns=0, vs=22, bw=604,
                   strip=bipolar_hslider(), frames=FADE_FRAMES, banks=bank))
    # CYCLE RESET: the rows (kit patch 11)
    r_off, r_on = list_rows("crow", CR_ROWS, 598, 88, 26, 234)
    lines.append(L("enum_v", cx=657 + 299, cy=104 + (3 * 90) // 2, label="", key="cycle_reset", options=",,", sw=598, sh=88,
                   img=r_off, img_on=r_on, banks=bank))
    # BARS (EVERY N BARS): a dashed box and 7 keys
    small_art(lines, "box_bars.svg", 602, 180, dashed(0, 0, 602, 180) + text(16, 28, "BARS", 16, CAP, spacing=1.5)
              + text(586, 27, "N for EVERY N BARS", 14, HINT, "end", italic=False), 655, 386, bank, "cycle_reset:2")
    k_off, k_on = seg_pics(82, 126)
    lines.append(L("enum_h", cx=663 + (7 * 82 + 12) // 2, cy=428 + 63, label="", key="reset_bars", options="1,2,4,8,16,32,64",
                   sw=82, sh=126, img=k_off, img_on=k_on, banks=bank, when="cycle_reset:2"))


def trig_masks():
    """The kit draws a when= picture over the TAB's picture (not the sub-page's), cropped 2 px larger than the picture and
    including the 34 px over a readout (shadow_skin.py, the mode images). Under each when= picture of the TRIG tab the
    tab's picture has the colour of the panel around it, so those edges match. The sub-page pictures cover the patches
    everywhere else. No patch reaches the 2 px edge of another sub-page's when= picture (the grey NOTES at x 612)."""
    o = ""
    for x, y, w, h, c in ((23, 508, 568, 106, WHITE),               # REPEATS, and the 34 px over its readout
                          (622, 198, 638, 142, WHITE),              # TRIGGER NOTE
                          (450, 206, 150, 64, WHITE),               # the hint of Delay Mode
                          (653, 384, 606, 184, WHITE),              # BARS
                          (224, 314, 384, 28, WIN)):                # the picture's Sync text
        o += '<rect x="%d" y="%d" width="%d" height="%d" fill="%s"/>' % (x, y, w, h, c)
    return o


def tab_trig(lines):
    """TRIG (0.5.8): two Q-Link sub-pages, Trigger and Timing. The header's page keys are on both."""
    lines.append("[tab TRIG]")
    lines.append("art file=%s" % write("page_trig.svg", page(trig_band() + trig_masks())))
    for i, name in enumerate(("TRIGGER", "TIMING")):
        off, on = lfo_key_pics(name)
        lines.append(L("button", cx=PK_X + i * (PK_W + PK_GAP) + PK_W // 2, cy=4 + PK_H // 2, w=PK_W, h=PK_H, label="",
                       key="trig_go", img=off, img_on=on, subpage=i))
    bank_trigger(lines)
    bank_timing(lines)
    for name in TRIG_PAGES:
        lines.append('qlinks "%s" = %s' % (name, TRIG_QLINKS[name]))


# 0.5.9 (stage 5, the MASTER tab; board F16 of set 15, the build spec of 2026-12-13): one page, no sub-pages, between
# DEST and SETUP. LEVEL (Level and Velocity to Level faders), SPREAD (a fader, four phase dials, a live line of the
# phase of D2 .. D4), OUTPUTS NOW (a meter for each destination) and the master FREEZE pad. No new screen parameter:
#   - the meters are display-only filmstrips bound to the outputs "+ D1 Mod" .. "+ D4 Mod" (562 .. 565). The engine
#     reports them with the picture cells, only while the page shows (engine.c MT_FIRST, path A of the spec), rounded to
#     the MT_FRAMES frames, so a report always moves a frame;
#   - the dial hands and the live line are display-only filmstrips bound to Spread itself, as the MIN and MAX marks of
#     the Dest windows bind to dN_min and dN_max: they move with the fader, and the engine reports nothing for them.
# The when= lines test plain controls only (freeze, dN_freeze, dN_on): MIDI Learn first.
NDEST = 4
MT_FRAMES = 30                                     # = engine.c MT_FRAMES: frame k lights k of the 29 segments
MT_X0, MT_PITCH, MT_Y, MT_W, MT_H = 581, 110, 126, 72, 400    # the wells (board F16)
MT_IN = 8                                          # the strip sits 8 px inside the well: 56 x 384
MT_SEG, MT_GAP = 9, 4                              # a segment 9 px high, 4 px gap: 29 x 13 = 377 of 384
MT_UNLIT = "#2A2F3A"
DIAL_X, DIAL_Y = 354, 198                          # the dials picture, 158 x 226: 2 x 2 dials, D1 top left
DIAL_R, DIAL_DX, DIAL_DY = 33, 90, 130             # radius; centre to centre
DIAL_C0 = (DIAL_X + 34, DIAL_Y + 33)               # D1's centre (388, 231)
HAND_S, HAND_FR = 64, 46                           # a hand strip: 64 x 64, frame k at Spread 2k (2 degree steps)
SPREAD_TX = (432, 474, 170, 50)                    # the live line: centre x, centre y, w, h; frame k = Spread k
SPREAD_FR = 91
FZ_X, FZ_Y, FZ_W, FZ_H = 1026, 190, 238, 308


def dial_centre(n):
    """The centre of destination n's dial (1 .. 4): D1 top left, D2 top right, D3 bottom left, D4 bottom right."""
    return DIAL_C0[0] + DIAL_DX * ((n - 1) % 2), DIAL_C0[1] + DIAL_DY * ((n - 1) // 2)


def meter_strip(d):
    """Destination d's meter (0 .. 3): frame k lights the k lowest of 29 segments in its colour (WAVE_FILL: the WINE
    of D3 is too dark on the well). Frame 0 is empty: the page's unlit segments show."""
    w, h = MT_W - 2 * MT_IN, MT_H - 2 * MT_IN
    col = rgba(WAVE_FILL[d], 255)

    def draw(dr, n, top):
        for s in range(n):
            y1 = top + h - 4 - s * (MT_SEG + MT_GAP)
            dr.rectangle([0, y1 - MT_SEG, w - 1, y1 - 1], fill=col)
    return strip_png("meter_%d.png" % (d + 1), w, h, MT_FRAMES, draw)


def unlit_segments(x, y):
    w, h = MT_W - 2 * MT_IN, MT_H - 2 * MT_IN
    o = '<rect x="%d" y="%d" width="%d" height="%d" rx="8" fill="%s" stroke="%s" stroke-width="3"/>' % (
        x, y, MT_W, MT_H, WIN, INK)
    for s in range(MT_FRAMES - 1):
        y1 = y + MT_IN + h - 4 - s * (MT_SEG + MT_GAP)
        o += '<rect x="%d" y="%d" width="%d" height="%d" fill="%s"/>' % (x + MT_IN, y1 - MT_SEG, w, MT_SEG, MT_UNLIT)
    return o


def hand_strip(n):
    """The hand of destination n's dial (2 .. 4): frame k points (n - 1) x 2k degrees clockwise from 12 o'clock (Spread
    2k), red, with the centre dot. Every frame is drawn, frame 0 too (Spread 0: the hand points up)."""
    import math
    from PIL import Image, ImageDraw
    S, K = HAND_S, 4                                       # drawn at 4 x, then scaled down: smooth edges
    im = Image.new("RGBA", (S, S * HAND_FR), (0, 0, 0, 0))
    for k in range(HAND_FR):
        big = Image.new("RGBA", (S * K, S * K), (0, 0, 0, 0))
        d = ImageDraw.Draw(big)
        a = math.radians((n - 1) * 2 * k)
        c = S * K / 2
        r = (DIAL_R - 7) * K
        d.line([c, c, c + r * math.sin(a), c - r * math.cos(a)], fill=rgba(RED, 255), width=4 * K)
        d.ellipse([c - 4.5 * K, c - 4.5 * K, c + 4.5 * K, c + 4.5 * K], fill=rgba(INK, 255))
        im.alpha_composite(big.resize((S, S), Image.LANCZOS), (0, k * S))
    im.save(os.path.join(ART, "hand_%d.png" % n), optimize=True)
    return "%s/hand_%d.png" % (REL, n)


def spread_text_strip():
    """The live line under the dials: frame k is "D2 +k, D3 +2k," over "D4 +3k" (Spread k degrees), in ink, centred."""
    from PIL import Image, ImageDraw, ImageFont
    _, _, w, h = SPREAD_TX
    font = ImageFont.truetype(titillium(), 19)
    im = Image.new("RGBA", (w, h * SPREAD_FR), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for k in range(SPREAD_FR):
        for j, s in enumerate(("D2 +%d, D3 +%d," % (k, 2 * k), "D4 +%d" % (3 * k))):
            l, t, r, b = font.getbbox(s)
            d.text(((w - (r - l)) / 2 - l, k * h + 1 + j * 24), s, font=font, fill=rgba(INK, 255))
    im.save(os.path.join(ART, "spread_text.png"), optimize=True)
    return "%s/spread_text.png" % REL


def master_freeze_pics():
    """The master FREEZE pad (board F16, 238 x 308): FREEZE and "tap to hold"; held: yellow, pressed, FROZEN and "tap to
    release" (the Dest pads' words, F16b)."""
    w, h = FZ_W, FZ_H

    def pic(on):
        body = text((w - 10) / 2, 140, "FROZEN" if on else "FREEZE", 46, INK, "middle", 1)
        body += text((w - 10) / 2, 180, "tap to release" if on else "tap to hold", 17, INK, "middle", 0)
        return svg(w, h, qbutton(w, h, YELLOW if on else WHITE, pressed=on, r=14, shadow=8, body=body))
    return write("mfreeze_off.svg", pic(False)), write("mfreeze_on.svg", pic(True))


def tab_master(lines):
    """MASTER (0.5.9): one page. Its Q-Link bank: Level, Velocity to Level, Spread, Freeze (the owner, M7)."""
    lines.append("[tab MASTER]")
    body = header("MASTER", "")
    # LEVEL: the two faders, captions over them; MPC writes each value under its fader
    body += panel(12, 64, 196, 554, WHITE) + text(28, 92, "LEVEL", 16, CAP, spacing=1.5)
    body += text(62, 113, "LEVEL", 13, INK, "middle", 1.5, italic=False)
    body += text(158, 113, "VELOCITY", 13, INK, "middle", 1.5, italic=False)
    # SPREAD: the fader, the dials (D1's hand is fixed: it adds 0), the texts
    body += panel(220, 64, 320, 554, WHITE) + text(236, 92, "SPREAD", 16, CAP, spacing=1.5)
    body += text(272, 113, "SPREAD", 13, INK, "middle", 1.5, italic=False)
    body += text(432, 150, "phase of each", 14, INK, "middle", italic=False)
    body += text(432, 168, "destination", 14, INK, "middle", italic=False)
    for n in range(1, NDEST + 1):
        cx, cy = dial_centre(n)
        body += '<circle cx="%d" cy="%d" r="%d" fill="%s" stroke="%s" stroke-width="3"/>' % (cx, cy, DIAL_R, WHITE, INK)
        if n == 1:
            body += '<rect x="%d" y="%d" width="4" height="%d" fill="%s"/>' % (cx - 2, cy - DIAL_R + 7, DIAL_R - 7, RED)
            body += '<circle cx="%d" cy="%d" r="4.5" fill="%s"/>' % (cx, cy, INK)
        body += '<rect x="%d" y="%d" width="40" height="18" rx="4" fill="%s" stroke="%s" stroke-width="2"/>' % (
            cx - 20, cy + DIAL_R + 10, DEST_FILL[n - 1], INK)
        body += text(cx, cy + DIAL_R + 24, "D%d" % n, 12, DEST_TEXT[n - 1], "middle")
    body += text(432, 528, "0 to 90° for each", 13, HINT, "middle")
    body += text(432, 546, "destination", 13, HINT, "middle")
    # OUTPUTS NOW: a well with 29 unlit segments for each destination, its tag under it
    body += panel(552, 64, 460, 554, WHITE) + text(568, 92, "OUTPUTS NOW", 16, CAP, spacing=1.5)
    for d in range(NDEST):
        x = MT_X0 + MT_PITCH * d
        body += unlit_segments(x, MT_Y)
        body += '<rect x="%d" y="538" width="60" height="26" rx="5" fill="%s" stroke="%s" stroke-width="3"/>' % (
            x + 6, DEST_FILL[d], INK)
        body += text(x + 36, 558, "D%d" % (d + 1), 16, DEST_TEXT[d], "middle")
    body += text(FZ_X + FZ_W / 2, 529, "holds all four outputs", 14, INK, "middle", italic=False)
    lines.append("art file=%s" % write("page_master.svg", page(body)))
    # the faders: the kit's own fader strip (shared, no new memory); their values under them
    for x, key, lab in ((30, "level", "LEVEL"), (126, "vel_level", "VELOCITY"), (240, "spread", "SPREAD")):
        lines.append(L("slider_v", cx=x + 32, cy=122 + 222, w=64, h=444, label=lab, key=key, ns=0, vs=26, bw=96))
    # Spread's live pictures: the hands of D2 .. D4 and the line under the dials
    for n in range(2, NDEST + 1):
        cx, cy = dial_centre(n)
        lines.append(L("meter", cx=cx, cy=cy, w=HAND_S, h=HAND_S, key="spread", strip=hand_strip(n), frames=HAND_FR))
    tx, ty, tw, th = SPREAD_TX
    lines.append(L("meter", cx=tx, cy=ty, w=tw, h=th, key="spread", strip=spread_text_strip(), frames=SPREAD_FR))
    # the meters, "off" under a destination that is off, and HELD over a destination that a FREEZE pad holds (two lines:
    # the master pad and its own, M5). A meter shows only while its destination is on (when=dN_on:1): MPC draws a meter
    # from getParameter of "+ Dn Mod", which holds its last value while the destination is off (Mod Runner relies on it),
    # so an Off destination showed its held value over "off" (device run S5). Hidden, the well shows the page's unlit
    # segments (unlit_segments), as frame 0 does.
    off = write("tag_off.svg", svg(72, 22, text(36, 16, "off", 15, INK, "middle", italic=False)))
    for d in range(NDEST):
        x, k = MT_X0 + MT_PITCH * d, "d%d" % (d + 1)
        lines.append(L("meter", cx=x + MT_W // 2, cy=MT_Y + MT_H // 2, w=MT_W - 2 * MT_IN, h=MT_H - 2 * MT_IN,
                       key=k + "_mod", strip=meter_strip(d), frames=MT_FRAMES, when=k + "_on:1"))
        lines.append(L("art", file=off, x=x, y=574, w=72, h=22, when=k + "_on:0"))
        for w in ("freeze:1", k + "_freeze:1"):
            lines.append(L("art", file="%s/held.svg" % REL, x=x + 4, y=102, w=64, h=22, when=w))
    fz_off, fz_on = master_freeze_pics()
    lines.append(L("toggle", cx=FZ_X + FZ_W // 2, cy=FZ_Y + FZ_H // 2, w=FZ_W, h=FZ_H, label="FREEZE", key="freeze", ns=0,
                   img=fz_off, img_on=fz_on))
    lines.append('qlinks "MASTER" = level,vel_level,spread,freeze')


def tab_setup(lines):
    """SETUP: N's Log panel and its dark panel of readouts (the value of each destination, Cycle, Port)."""
    body = header("SETUP", "")
    lines.append("[tab SETUP]")
    lines.append("art file=@SETUP")
    body += panel(12, 64, 400, 552, WHITE)
    body += text(32, 108, "LOG", 28, INK, spacing=2)
    body += text(32, 146, "Writes each send to swlt.log", 20, "#3D4247", italic=False)
    body += text(32, 172, "in the plugin folder.", 20, "#3D4247", italic=False)
    off, on = pill_pics("log", 200, 84, 30)
    lines.append(L("toggle", cx=132, cy=262, w=200, h=84, label="LOG", key="log", ns=0, img=off, img_on=on))
    # Max Rate (from version 1's ROUTING page): one setting for all destinations, a 2 x 2 group under Log
    body += '<rect x="32" y="330" width="360" height="2" fill="%s"/>' % INK
    body += text(32, 372, "MAX RATE", 28, INK, spacing=2)
    body += text(32, 402, "messages a second, each destination", 18, "#3D4247", italic=False)
    mr_off, mr_on = seg_pics(180, 92)
    lines.append(L("enum_h", cx=212, cy=420 + 46, label="", key="max_rate", options="10,25,50 DEFAULT,100", sw=180, sh=92, rows=2,
                   img=mr_off, img_on=mr_on))
    # 0.5 (board F17): the Retrigger switch of 0.4 is gone. `retrig` is Trigger Mode now, five options (the TRIG tab of
    # stage 4), and a two-state switch cannot show five. The readout window takes the whole right side.
    PX, PY, PW, PH = 424, 64, 844, 552
    body += window(PX, PY, PW, PH)
    rows = [("VALUE 1", "d1_value"), ("VALUE 2", "d2_value"), ("VALUE 3", "d3_value"), ("VALUE 4", "d4_value"),
            ("CYCLE", "cycle"), ("PORT", "port")]
    rh = (PH - 24) / len(rows)
    sstrip = glyph_strip("glyph_setup.png", 19, 52, 33)
    for i, (cap, key) in enumerate(rows):
        y = PY + 12 + i * rh
        if key.endswith("_value"):    # VALUE 1 to 4: a 70 px number tile in the destination's fill, then VALUE in white
            n = int(key[1])
            body += '<rect x="%g" y="%g" width="70" height="%g" rx="8" fill="%s"/>' % (PX + 20, y + 6, rh - 12, DEST_FILL[n - 1])
            body += text(PX + 55, y + rh / 2 + 11, str(n), 30, DEST_TEXT[n - 1], "middle")
            body += text(PX + 108, y + rh / 2 + 7, "VALUE", 20, WHITE, spacing=2)
        else:
            body += text(PX + 28, y + rh / 2 + 7, cap, 20, YELLOW, spacing=2)
        if i < len(rows) - 1:
            body += '<rect x="%d" y="%d" width="%d" height="2" fill="#3A3F4D"/>' % (PX + 24, y + rh - 1, PW - 48)
        if key == "port":             # a text that changes only when the port does: a readout is fine
            lines.append(L("readout", cx=PX + PW - 28 - 280, cy=int(y + rh / 2), w=560, h=56, label="", key=key, box=0, tsize=44,
                           tcolor="FDFDFD", tweight="bold", talign="right"))
        elif key == "cycle":
            text_cells(lines, "cy_%02d", NCELL_C, PX + PW - 28, int(y + rh / 2), 19, 52, sstrip)
        else:
            text_cells(lines, key[:3] + "vc%02d", NCELL_V, PX + PW - 28, int(y + rh / 2), 19, 52, sstrip)
    lines.append('qlinks "SETUP" = -')   # settings only (Log, Max Rate): no Q-Link (the owner, 2026-11-23)
    path = write("page_setup.svg", page(body))
    lines[lines.index("art file=@SETUP")] = "art file=%s" % path


def main():
    os.makedirs(ART, exist_ok=True)
    for f in os.listdir(ART):   # no stale pictures from an earlier run
        os.remove(os.path.join(ART, f))
    lines = [
        "# Super Wavetable LFO Turbo, skin version 2. WRITTEN BY plugin/swlt/skin/make_skin.py: change that script, not this file.",
        "# LFO: the tiles of the owner's mockups S/U, a wave preview of Table and Morph. DEST: the final destination page",
        "# (design handoff of 2026-11-23), one Q-Link sub-page per destination, each with the views LEVEL, WAVE, OUT and",
        "# QUANT (0.5 stage 2 and 0.5.7, when=dN_view:k). SETUP: the N mockup, with Max Rate. TRIG (0.5.8): the",
        "# sub-pages Trigger and Timing (boards F6 and F7 of set 15), between LFO and DEST. MASTER (0.5.9): one page",
        "# (board F16), between DEST and SETUP.",
        "# Colours and type: mockup Q. A number field under when= is buttons and a readout (a stepper there loses its arrows).",
        "art_css=skin/skin.css",
        "theme_bg=F3EBDD", "theme_ink=15171C", "theme_ink_dim=15171C", "theme_accent=E5262B", "theme_accent_hi=E5262B",
        "theme_line=15171C", "theme_lcd=0C0E14", "theme_knob_face=FFC61A", "theme_knob_ring=15171C", "theme_knob_dot=E5262B",
        "theme_seg_active=1D3FB0", "theme_seg_inactive=FDFDFD", "theme_seg_active_tx=FDFDFD", "theme_btn_text_plain=15171C",
        "",
    ]
    tab_lfo(lines)
    lines.append("")
    tab_trig(lines)
    lines.append("")
    tab_dest(lines)
    lines.append("")
    tab_master(lines)
    lines.append("")
    tab_setup(lines)
    with open(os.path.join(PLUG, "layout.conf"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote %s and %d files in %s" % (os.path.join(PLUG, "layout.conf"), len(os.listdir(ART)), ART))


if __name__ == "__main__":
    main()

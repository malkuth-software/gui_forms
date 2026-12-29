"""Draws the figures of the "How GUI.Forms works" pages as SVG files beside this one, and those of
"So you want to build on GUI.Forms" into docs/build-on/diagrams.

    python3 make_diagrams.py

Every figure is drawn for the text column: a viewBox at most 680 units wide and no
label under 14 units, so labels show at about 13 px or more in the column. Text is
measured with Portsmouth's own advance widths, read from the bundled faces
(gui_forms/assets/fonts, or the folder named by GF_FONTS), and every box and gap is
sized from measured text. The SVG names Portsmouth (and Portsmouth Mono for code);
docs/_ext/gf_figure.py removes those names on the page, which sets Portsmouth, so a
code label is measured as the wider of the two faces.

Colors stay literal hex fill and stroke attributes and the background stays one
full-size white rect: gf_figure.py turns each color into a class with a dark-mode
counterpart and removes the background.

Conventions: layers run horizontally; a line between them is labelled with what is
given; a line starts at whoever names and ends at what it names (solid writes,
dashed reads); stores start no line. Each figure is checked as it is written: a label
that leaves the figure, overlaps another label or is crossed by a line or a box edge
is printed.
"""
from pathlib import Path
import html
import json
import math
import os
import re
import struct

OUT = Path(__file__).resolve().parent
INK, MUTED, LINE, BAND, ACC, AMB, WHITE = '#1f2328', '#57606a', '#8c959f', '#f6f8fa', '#0b57d0', '#9a6700', '#ffffff'
GRN, PUR, RED, ORG, MAG, BLU, TEAL = '#1a7f37', '#8250df', '#cf222e', '#bc4c00', '#bf3989', '#0969da', '#1b7c83'
FONT = 'Portsmouth, sans-serif'
MONO_FONT = 'Portsmouth Mono, monospace'
W = 680          # figure width
L, R = 20, 660   # left and right margins
SZ = 14          # smallest label size
LH = 18          # line height of 14-unit text


# ---------------------------------------------------------------- font metrics
class Face:
    """Advance widths of one TrueType face: cmap formats 4 and 12, hmtx, head."""

    def __init__(self, path):
        d = path.read_bytes()
        self.d = d
        tables = {}
        for i in range(struct.unpack('>H', d[4:6])[0]):
            tag, _, off, length = struct.unpack('>4sIII', d[12 + 16 * i: 28 + 16 * i])
            tables[tag.decode('latin-1')] = (off, length)
        head = tables['head'][0]
        self.upem = struct.unpack('>H', d[head + 18: head + 20])[0]
        hhea = tables['hhea'][0]
        count = struct.unpack('>H', d[hhea + 34: hhea + 36])[0]
        hmtx = tables['hmtx'][0]
        self.adv = [struct.unpack('>H', d[hmtx + 4 * i: hmtx + 4 * i + 2])[0] for i in range(count)]
        self.cmap = {}
        cmap = tables['cmap'][0]
        for i in range(struct.unpack('>H', d[cmap + 2: cmap + 4])[0]):
            _, _, off = struct.unpack('>HHI', d[cmap + 4 + 8 * i: cmap + 12 + 8 * i])
            sub = cmap + off
            fmt = struct.unpack('>H', d[sub: sub + 2])[0]
            if fmt == 4:
                self._format4(sub)
            elif fmt == 12:
                self._format12(sub)

    def _format4(self, sub):
        d = self.d
        seg2 = struct.unpack('>H', d[sub + 6: sub + 8])[0]
        n = seg2 // 2
        ends = struct.unpack(f'>{n}H', d[sub + 14: sub + 14 + seg2])
        at = sub + 16 + seg2
        starts = struct.unpack(f'>{n}H', d[at: at + seg2])
        deltas = struct.unpack(f'>{n}h', d[at + seg2: at + 2 * seg2])
        ranges_at = at + 2 * seg2
        ranges = struct.unpack(f'>{n}H', d[ranges_at: ranges_at + seg2])
        for k in range(n):
            for c in range(starts[k], ends[k] + 1):
                if c == 0xFFFF:
                    continue
                if ranges[k] == 0:
                    g = (c + deltas[k]) & 0xFFFF
                else:
                    a = ranges_at + 2 * k + ranges[k] + 2 * (c - starts[k])
                    g = struct.unpack('>H', d[a: a + 2])[0]
                    if g:
                        g = (g + deltas[k]) & 0xFFFF
                self.cmap.setdefault(c, g)

    def _format12(self, sub):
        d = self.d
        for i in range(struct.unpack('>I', d[sub + 12: sub + 16])[0]):
            a, b, g = struct.unpack('>III', d[sub + 16 + 12 * i: sub + 28 + 12 * i])
            for c in range(a, b + 1):
                self.cmap.setdefault(c, g + c - a)

    def width(self, s, size):
        total = 0.0
        for ch in s:
            g = self.cmap.get(ord(ch))
            if g is None:            # drawn from a fallback face: allow a wide glyph
                total += 0.62 * self.upem
            else:
                total += self.adv[min(g, len(self.adv) - 1)]
        return total * size / self.upem


def _font_dir():
    for d in (os.environ.get('GF_FONTS'), OUT.parents[2] / 'assets' / 'fonts', OUT.parent / 'fonts'):
        if d and (Path(d) / 'Portsmouth.ttf').is_file():
            return Path(d)
    raise SystemExit('Portsmouth.ttf not found: set GF_FONTS to the folder holding the Portsmouth faces')


_FD = _font_dir()
REG, BOLD, MONO = Face(_FD / 'Portsmouth.ttf'), Face(_FD / 'Portsmouth-Bold.ttf'), Face(_FD / 'PortsmouthMono.ttf')


def tw(s, size=SZ, bold=False, mono=False):
    """Width of `s`; code is measured as the wider of Portsmouth Mono and Portsmouth."""
    w = (BOLD if bold else REG).width(s, size)
    if mono:
        w = max(w, MONO.width(s, size))
    return w


def wrap(s, width, size=SZ, bold=False, mono=False):
    """Lines of `s` no wider than `width`; a word too long breaks after / _ or ::."""
    out = []
    for para in s.split('\n'):
        line = ''
        for word in para.split(' '):
            cand = word if not line else line + ' ' + word
            if tw(cand, size, bold, mono) <= width:
                line = cand
                continue
            if line:
                out.append(line)
                line = ''
            if tw(word, size, bold, mono) <= width:
                line = word
                continue
            for piece in re.split(r'(?<=/)|(?<=_)|(?<=::)', word):
                cand = line + piece
                if line and tw(cand, size, bold, mono) > width:
                    out.append(line)
                    line = piece
                else:
                    line = cand
        out.append(line)
    return out


def widest(lines, size=SZ, bold=False, mono=False):
    return max((tw(t, size, bold, mono) for t in lines), default=0)


# ---------------------------------------------------------------- drawing
class Box:
    def __init__(self, x, y, w, h):
        self.x, self.y, self.w, self.h = x, y, w, h

    @property
    def r(self): return self.x + self.w

    @property
    def b(self): return self.y + self.h

    @property
    def cx(self): return self.x + self.w / 2

    @property
    def cy(self): return self.y + self.h / 2


def _hits(p, q, box):
    """Does segment p-q meet the rectangle (x0, y0, x1, y1)? Liang-Barsky."""
    (x1, y1), (x2, y2) = p, q
    dx, dy = x2 - x1, y2 - y1
    t0, t1 = 0.0, 1.0
    for pp, qq in ((-dx, x1 - box[0]), (dx, box[2] - x1), (-dy, y1 - box[1]), (dy, box[3] - y1)):
        if pp == 0:
            if qq < 0:
                return False
            continue
        t = qq / pp
        if pp < 0:
            t0 = max(t0, t)
        else:
            t1 = min(t1, t)
        if t0 > t1:
            return False
    return True


class Svg:
    def __init__(self, h=0, w=W):
        assert w <= 680, w
        self.w, self.h = w, h
        self.items, self.texts, self.segs, self.markers = [], [], [], []
        self.bands = []

    # -- primitives
    def text(self, x, y, s, size=SZ, fill=INK, anchor='start', bold=False, mono=False):
        assert size >= SZ, (s, size)
        w = tw(s, size, bold, mono)
        x0 = x if anchor == 'start' else (x - w / 2 if anchor == 'middle' else x - w)
        self.texts.append((x0, y - 0.74 * size, x0 + w, y + 0.22 * size, s))
        ff = f' font-family="{MONO_FONT}"' if mono else ''
        ta = '' if anchor == 'start' else f' text-anchor="{anchor}"'
        fw = ' font-weight="700"' if bold else ''
        self.items.append(f'<text x="{x:.1f}" y="{y:.1f}"{ff} font-size="{size}" fill="{fill}"{ta}{fw}>{html.escape(s)}</text>')
        return w

    def lines(self, x, y, ls, size=SZ, fill=INK, anchor='start', bold=False, mono=False, lh=LH):
        for i, t in enumerate(ls):
            self.text(x, y + i * lh, t, size, fill, anchor, bold, mono)
        return y + len(ls) * lh

    def para(self, x, y, s, width=R - L, size=SZ, fill=MUTED, bold=False, mono=False, lh=LH, anchor='start'):
        """Wrapped text from baseline y; returns the baseline after it."""
        return self.lines(x, y, wrap(s, width, size, bold, mono), size, fill, anchor, bold, mono, lh)

    def rect(self, x, y, w, h, fill=WHITE, stroke=LINE, r=6, sw=1.2, dash=None, check=True, at=None):
        d = f' stroke-dasharray="{dash}"' if dash else ''
        st = f' stroke="{stroke}" stroke-width="{sw}"' if sw else ''
        el = f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{r}" fill="{fill}"{st}{d}/>'
        if at is None:
            self.items.append(el)
        else:
            self.items.insert(at, el)
        if check and sw:
            self.segs += [((x, y), (x + w, y)), ((x + w, y), (x + w, y + h)), ((x, y + h), (x + w, y + h)), ((x, y), (x, y + h))]
        return Box(x, y, w, h)

    def circle(self, x, y, r, fill, stroke=None, sw=0):
        st = f' stroke="{stroke}" stroke-width="{sw}"' if stroke else ''
        self.items.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r}" fill="{fill}"{st}/>')

    def poly(self, pts, col=LINE, sw=1.5, dash=None, arrow=True, check=True, start_arrow=False):
        d = f' stroke-dasharray="{dash}"' if dash else ''
        m = ''
        if arrow or start_arrow:
            if col not in self.markers:
                self.markers.append(col)
            if arrow:
                m += f' marker-end="url(#a{col[1:]})"'
            if start_arrow:
                m += f' marker-start="url(#a{col[1:]})"'
        p = ' '.join(f'{x:.1f},{y:.1f}' for x, y in pts)
        self.items.append(f'<polyline points="{p}" fill="none" stroke="{col}" stroke-width="{sw}"{d}{m}/>')
        if check:
            self.segs += list(zip(pts, pts[1:]))

    def writes(self, pts, col):
        self.poly(pts, col, 1.6)

    def reads(self, pts, col):
        self.poly(pts, col, 1.6, '6 4')

    def label(self, x, y, s, col=MUTED, anchor='start', bold=False, bg=WHITE, mono=False):
        """One line of text on a ground of its own, for a label that sits on a line."""
        w = tw(s, SZ, bold, mono)
        x0 = x if anchor == 'start' else (x - w / 2 if anchor == 'middle' else x - w)
        self.items.append(f'<rect x="{x0 - 3:.1f}" y="{y - 12:.1f}" width="{w + 6:.1f}" height="17" fill="{bg}"/>')
        self.text(x, y, s, SZ, col, anchor, bold, mono)

    def labels(self, x, y, ls, col=MUTED, anchor='start', bold=False, bg=WHITE):
        for i, t in enumerate(ls):
            self.label(x, y + i * LH, t, col, anchor, bold, bg)
        return y + len(ls) * LH

    # -- composites
    def node(self, x, y, w, title, sub=(), col=INK, h=None, fill=WHITE, mono=False, sw=1.6,
             tcol=None, subcol=MUTED, dash=None, pad=9, size=SZ):
        """A box sized from its measured text: bold title, then muted lines."""
        tl = wrap(title, w - 2 * pad, size, True, mono) if title else []
        sl = []
        for t in sub:
            sl += wrap(t, w - 2 * pad, SZ)
        lh_t = round(size * 1.3)
        need = len(tl) * lh_t + len(sl) * LH + 12
        h = max(h or 0, need)
        self.rect(x, y, w, h, fill, col, 6, sw, dash)
        top = y + (h - (len(tl) * lh_t + len(sl) * LH)) / 2
        for i, t in enumerate(tl):
            self.text(x + w / 2, top + i * lh_t + lh_t / 2 + 0.36 * size, t, size, tcol or col, 'middle', True, mono)
        top += len(tl) * lh_t
        for i, t in enumerate(sl):
            self.text(x + w / 2, top + i * LH + LH / 2 + 5, t, SZ, subcol, 'middle')
        return Box(x, y, w, h)

    def begin_band(self, y, title, sub='', x=L, w=R - L, col=INK, hw=None, at_bottom=False):
        """A horizontal layer: title (and a short description) at its top left, or
        under its contents when lines enter it from above."""
        idx = len(self.items)
        if at_bottom:
            self.bands.append((idx, x, y, w, (title, sub, col)))
            return y + 12
        tw_ =self.text(x + 12, y + 22, title, SZ, col, bold=True)
        nxt = y + 22
        if sub and hw:            # description in a block under the title, hw wide
            nxt = self.para(x + 12, y + 22 + LH, sub, hw) - LH
        elif sub:
            room = w - 24 - tw_ - 12
            ls = wrap(sub, room)
            if len(ls) == 1:
                self.text(x + 24 + tw_, y + 22, sub, SZ, MUTED)
            else:
                nxt = self.para(x + 12, y + 22 + LH, sub, w - 24) - LH
        self.bands.append((idx, x, y, w, None))
        return nxt + 14          # first free y inside the band

    def end_band(self, bottom):
        """Close the band below `bottom` (its contents); returns the band's bottom edge."""
        idx, x, y, w, foot = self.bands.pop()
        if foot:
            title, sub, col = foot
            tw_ = self.text(x + 12, bottom + 22, title, SZ, col, bold=True)
            if sub and tw(sub) <= w - 36 - tw_:
                self.text(x + 24 + tw_, bottom + 22, sub, SZ, MUTED)
                bottom += 34
            elif sub:
                bottom = self.para(x + 12, bottom + 22 + LH, sub, w - 24) - 2
            else:
                bottom += 34
        self.items.insert(idx, f'<rect x="{x}" y="{y:.1f}" width="{w}" height="{bottom - y:.1f}" rx="8" fill="{BAND}" stroke="{LINE}" stroke-width="1"/>')
        self.segs += [((x, y), (x + w, y)), ((x + w, y), (x + w, bottom)), ((x, bottom), (x + w, bottom)), ((x, y), (x, bottom))]
        return bottom

    def header(self, title, sub=None):
        self.text(L, 32, title, 18, INK, bold=True)
        if not sub:
            return 52
        return self.para(L, 58, sub) - 4

    # -- output
    def problems(self):
        out = []
        T = self.texts
        for i, a in enumerate(T):
            if a[0] < 0 or a[2] > self.w + 0.5 or a[1] < 0 or a[3] > self.h:
                out.append(f'outside the figure: {a[4]!r}')
            for b in T[i + 1:]:
                if a[0] < b[2] + 4 and b[0] < a[2] + 4 and a[1] < b[3] - 0.5 and b[1] < a[3] - 0.5:
                    out.append(f'labels overlap: {a[4]!r} / {b[4]!r}')
            box = (a[0] - 2, a[1], a[2] + 2, a[3])
            for p, q in self.segs:
                if _hits(p, q, box):
                    out.append(f'line or edge through: {a[4]!r} at {p}-{q}')
                    break
        return out

    def out(self, name, title):
        self.h = math.ceil(self.h)
        defs = ''.join(f'<marker id="a{c[1:]}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" '
                       f'orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{c}"/></marker>' for c in self.markers)
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="{self.w}" height="{self.h}" '
                f'font-family="{FONT}" role="img" aria-label="{html.escape(title)}">'
                f'<defs>{defs}</defs>'
                f'<rect width="{self.w}" height="{self.h}" fill="{WHITE}"/>')
        (OUT / name).write_text(head + '\n' + '\n'.join(self.items) + '\n</svg>\n', encoding='utf-8')
        probs = self.problems()
        print(f'{name}: {self.w} x {self.h}' + ('' if not probs else f', {len(probs)} problems'))
        for p in probs:
            print('   ', p)


LEGEND = 'A line starts at whoever names and ends at what it names. Solid: writes. Dashed: reads.'


def steps_row(s, x, y, w, items, gap, col=LINE, tcol=INK, fill=WHITE, bold=False, arrows=True, h=None, mono=()):
    """Equal boxes in a row, each item wrapped to fit; optional arrows between."""
    n = len(items)
    bw = (w - gap * (n - 1)) / n
    hs = []
    for t in items:
        ls = wrap(t, bw - 14, SZ, bold, t in mono)
        hs.append(len(ls) * LH + 12)
    hh = max(h or 0, max(hs))
    boxes = []
    for i, t in enumerate(items):
        bx = x + i * (bw + gap)
        boxes.append(s.node(bx, y, bw, t if bold else '', [] if bold else [t], col, hh, fill, t in mono, 1.3,
                            tcol, tcol, pad=7))
        if arrows and i:
            s.poly([(bx - gap + 1, y + hh / 2), (bx - 1, y + hh / 2)], LINE, 1.4)
    return boxes


# ================================================================ figures
FIGS = {}


def figure(fn):
    FIGS[fn.__name__] = fn
    return fn


# ---------------------------------------------------------------- window loop: entries and damage collection
@figure
def window_loop():
    s = Svg()
    y = s.header('GUI.Forms window loop: entries and damage collection',
                 'A window collects damage when input changes the display. A separate wake runs scheduled work and sets the next deadline.')
    y0 = y + 6
    y = s.begin_band(y0, 'UI thread loop')
    y = s.para(L + 12, y + 4, 'macOS: AppKit run loop · Windows: host loop over Win32 messages, bounded turns · '
               'Linux: host step over X11 events · tests: explicit pump', R - L - 24)
    band_b = s.end_band(y - 6)
    # five entries that end in damage collection
    ent = [('input and window events', []), ('dispatch wake', ['begin_invoke / invoke']),
           ('paint, schedule, live-surface wake', []), ('wake timer', ['armed at next_wake()']),
           ('display tick', ['only while wanted'])]
    ew, eg = 124, 5
    ey = band_b + 30
    eh = 0
    for t, sub in ent:
        eh = max(eh, len(wrap(t, ew - 18, SZ, True)) * 18 + sum(len(wrap(x, ew - 18)) for x in sub) * LH + 12)
    xs = [L + i * (ew + eg) for i in range(5)]
    for x, (t, sub) in zip(xs, ent):
        s.poly([(x + ew / 2, band_b), (x + ew / 2, ey)])
        s.node(x, ey, ew, t, sub, INK, eh)
    # dispatch boxes
    dy = ey + eh + 34
    d1 = s.node(L, dy, 150, 'HostSession::dispatch', ['Window dispatch: one event, to completion'], LINE, None, WHITE, True, 1.3, INK)
    d2 = s.node(L + 160, dy, 150, 'drain_posted_work()', ['one FIFO snapshot, at most 1,024'], LINE, d1.h, WHITE, True, 1.3, INK)
    s.poly([(xs[0] + ew / 2, ey + eh), (xs[0] + ew / 2, dy)])
    s.poly([(xs[1] + ew / 2, ey + eh), (xs[1] + ew / 2, dy)])
    # damage collection
    cy0 = dy + d1.h + 34
    for x in (xs[0] + ew / 2, xs[1] + ew / 2):
        s.poly([(x, dy + d1.h), (x, cy0)])
    for x in xs[2:]:
        s.poly([(x + ew / 2, ey + eh), (x + ew / 2, cy0)])
    y = s.begin_band(cy0, 'DAMAGE COLLECTION', 'Windows and AppKit')
    y = s.para(L + 12, y + 4, 'Ordinary input and repaint use steps 2 to 6. A scheduler wake, a display tick or a lifecycle change also runs steps 1 and 7.', R - L - 24) - 4
    steps = ['1  poll frame schedule', '2  publish accessibility', '3  take_damage', '4  take scroll copies',
             '5  ask OS to redraw', '6  start display tick if wanted', '7  set next wake']
    bw, gap = (R - L - 24 - 3 * 10) / 4, 10
    cols = [0, 1, 2, 3, 0, 1, 3]        # column 2 of the second row stays free for take_damage's line
    boxes = []
    for k, t in enumerate(steps):
        ry = y + (k // 4) * 58
        hl = t.startswith("3")
        bx = L + 12 + cols[k] * (bw + gap)
        boxes.append(s.node(bx, ry, bw, t if hl else "", [] if hl else [t], ACC if hl else LINE, 48, WHITE,
                            hl, 1.6 if hl else 1.2, ACC, INK, pad=7))
    cb = s.end_band(y + 58 + 48 + 12)
    # outlets
    oy = cb + 44
    o2 = s.node(L, oy, 300, "draw request", ['from the OS, for the asked region: draw and present, next figure'], INK, None, WHITE, False, 1.6)
    o1 = s.node(R - 300, oy, 300, "frame preparation", ["runs inside take_damage: next figure"], ACC, o2.h, WHITE, False, 1.6)
    t3, t5 = boxes[2], boxes[4]
    s.poly([(t3.cx, t3.b), (t3.cx, cb + 20), (o1.cx, cb + 20), (o1.cx, oy)], ACC, 1.6)
    s.poly([(t5.cx, t5.b), (t5.cx, oy)], LINE, 1.5, "5 4")
    s.label(t5.cx + 8, cb + 28, "asks OS to redraw region", MUTED)
    # notes
    ny = oy + o1.h + 22
    at = len(s.items)
    nb1 = s.lines(L + 12, ny + 24, ['Nothing owed:'], SZ, INK, bold=True)
    nb1 = s.para(L + 12, nb1, 'no redraw asked, no timer armed. Window sleeps.', 286)
    nb2 = s.lines(R - 310 + 12, ny + 24, ['A write:'], SZ, INK, bold=True)
    nb2 = s.para(R - 310 + 12, nb2, 'value changes now, mark recorded, one paint wake. No layout and no paint at a write.', 286)
    nh = max(nb1, nb2) - ny - 4
    s.rect(L, ny, 310, nh, WHITE, LINE, 6, 1.2, "4 3", at=at)
    s.rect(R - 310, ny, 310, nh, WHITE, LINE, 6, 1.2, "4 3", at=at)
    y = ny + nh + 26
    for t in ['Native entries are declared fail-fast edges (call_failing_fast). Layers: Interaction (entries, dispatch), '
              'Evaluation, Acquisition, Production, Generation, Emission.',
              'Hidden window (occluded or minimized): size, raster and pictures kept; motion jumps to its end; only '
              'non-resting UI timers wake it.',
              'First frame: painted before a window is shown, on every host. A post from another thread takes no lock '
              'and asks for a wake only when none is already asked.',
              'Entries shown are macOS\'s.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('window-loop.svg', 'GUI.Forms window loop: entries and damage collection')


# ---------------------------------------------------------------- window loop: frame preparation, draw and present
@figure
def window_loop_frame():
    s = Svg()
    y = s.header('GUI.Forms window loop: frame preparation, draw and present')
    e1 = s.node(L, y + 8, 260, 'take_damage', ['damage collection, step 3'], ACC, None, WHITE, True)
    e2 = s.node(R - 260, y + 8, 260, 'draw request', ['from the OS, for the asked region'], INK, e1.h)
    py = e1.b + 30
    s.poly([(e1.cx, e1.b), (e1.cx, py)], ACC, 1.6)
    y = s.begin_band(py, 'FRAME PREPARATION', 'Window frame sequence (FrameSequence::prepare_frame); inside take_damage and again at draw', col=ACC)
    pst = [('settle', 'Evaluation'), ('resolve', 'Acquisition'), ('layout', 'Evaluation'), ('draw order', 'Production'),
           ('describe', 'Production'), ('present', 'Acquisition'), ('plan', 'Production'), ('region', 'Production')]
    bw, gap = 122, 18
    for r in range(2):
        ry = y + r * 74
        for i in range(4):
            t, layer = pst[r * 4 + i]
            bx = L + 12 + i * (bw + gap)
            s.node(bx, ry, bw, t, [], LINE, 34, WHITE, tcol=INK)
            s.text(bx + bw / 2, ry + 52, layer, SZ, MUTED, 'middle')
            if i:
                s.poly([(bx - gap + 1, ry + 17), (bx - 1, ry + 17)], LINE, 1.4)
    s.poly([(L + 12 + 3 * (bw + gap) + bw, y + 17), (L + 12 + 4 * (bw + gap) - 4, y + 17), (L + 12 + 4 * (bw + gap) - 4, y + 62),
            (L + 4, y + 62), (L + 4, y + 74 + 17), (L + 11, y + 74 + 17)], LINE, 1.4)
    y = s.para(L + 12, y + 74 + 74, 'driven by per-control bits (resolve_owed, describe_owed, present_owed): cost follows what changed', 560)
    pb = s.end_band(y - 4)
    # draw and present
    wy = pb + 34
    s.poly([(e2.r - 20, e2.b), (e2.r - 20, wy)], INK, 1.6)
    y = s.begin_band(wy, 'DRAW AND PRESENT')
    dst = ['open\nframe', 'scroll\ncopies', 'live frame\ncopies', 'paint\nfrom plan', 'close\nframe', 'present', 'receipt']
    gap = 12
    ws = [widest(t.split('\n')) + 16 for t in dst]
    extra = (R - L - 24 - sum(ws) - gap * 6) / 7
    x = L + 12
    xs = []
    for i, t in enumerate(dst):
        w = ws[i] + extra
        s.rect(x, y, w, 48, WHITE, LINE, 6, 1.2)
        ls = t.split('\n')
        s.lines(x + w / 2, y + 24 - (len(ls) - 1) * 9 + 5, ls, SZ, INK, 'middle')
        if i:
            s.poly([(x - gap + 1, y + 24), (x - 1, y + 24)], LINE, 1.4)
        xs.append((x, x + w))
        x += w + gap
    by = y + 48 + 12
    g0, g1 = xs[0][0], xs[4][1]
    e0, e1_ = xs[5][0], xs[6][1]
    s.poly([(g0, by - 4), (g0, by), (g1, by), (g1, by - 4)], MUTED, 1.2, None, False)
    s.poly([(e0, by - 4), (e0, by), (e1_, by), (e1_, by - 4)], MUTED, 1.2, None, False)
    s.text(g0, by + 20, 'Generation', SZ, INK, bold=True)
    yg = s.para(g0, by + 38, 'select items, generate pixels (open frame to close frame)', g1 - g0)
    s.text(e0, by + 20, 'Emission', SZ, INK, bold=True)
    ye = s.para(e0, by + 38, 'buffers, presentation, pacing', e1_ - e0)
    db = s.end_band(max(yg, ye) - 4)
    y = s.para(L, db + 28, 'Live surface publishing alone: row copy of changed rows plus repaint of what sits above; no describe, no layout.')
    s.h = y - 6
    s.out('window-loop-frame.svg', 'GUI.Forms window loop: frame preparation, draw and present')



# ---------------------------------------------------------------- press and release
WF_PRESS = [('press', [('s', 'WM_LBUTTONDOWN queued for target control HWND', ''),
                       ('s', 'DispatchMessage → that control\'s WndProc', ''),
                       ('s', 'focus: WM_KILLFOCUS / WM_SETFOCUS sent', 'nested WndProc calls'),
                       ('e', 'Enter  GotFocus  LostFocus  Leave', 'documented mouse order'),
                       ('e', 'Validating  Validated', 'cancel: later messages in flight'),
                       ('s', 'capture set', ''),
                       ('e', 'MouseDown', '')])]
WF_RELEASE = [('release', [('s', 'WM_LBUTTONUP → WndProc', ''),
                           ('e', 'Click', 'control still captured'),
                           ('e', 'MouseClick', ''),
                           ('e', 'MouseUp', 'last'),
                           ('s', 'capture released → WM_CAPTURECHANGED', 'sent'),
                           ('e', 'MouseCaptureChanged', '')]),
              ('later', [('s', 'WM_PAINT per HWND when queue is empty', 'OnPaintBackground, OnPaint')])]
GF_PRESS = [('press', [('s', 'host normalizes → dispatch_pointer', 'queued if describing'),
                       ('s', 'interaction state notes event', 'state before events'),
                       ('s', 'target: captured control, else hit test', 'forces dirty layout'),
                       ('e', 'pointer preview, root → target', 'handled ends route'),
                       ('s', 'request_focus: old control validates', 'cancel consumes press'),
                       ('e', 'old: LostFocus, Leave;  new: Enter, GotFocus', 'old ends before new begins'),
                       ('s', 'pressed set, pointer captured', ''),
                       ('e', 'MouseDown', 'then bubble to root')])]
GF_RELEASE = [('release', [('s', 'pressed cleared, capture released', 'before any handler'),
                           ('e', 'pointer preview', ''),
                           ('e', 'MouseUp', 'suppress_click cancels rest'),
                           ('e', 'Click', 'control already released'),
                           ('e', 'MouseClick', ''),
                           ('e', 'activation: on_activate, clicked', 'buttons'),
                           ('e', 'MouseCaptureChanged', '')]),
              ('after dispatch', [('s', 'damage collection → settle → frame, if a mark owes one', 'whole window, once')])]


def _pr_column(s, x, y, w, title, sub, color, groups):
    at = len(s.items)
    s.text(x + 12, y + 26, title, 16, color, bold=True)
    yy = s.para(x + 12, y + 26 + 22, sub, w - 24) - 4
    for gname, rows in groups:
        s.text(x + 12, yy + 10, gname, SZ, MUTED, bold=True)
        yy += 22
        for kind, t, note in rows:
            ev = kind == 'e'
            ls = wrap(t, w - 44, SZ, ev, ev)
            ns = wrap(note, w - 44) if note else []
            h = (len(ls) + len(ns)) * LH + 10
            s.rect(x + 12, yy, w - 24, h, WHITE, color if ev else LINE, 5, 1.6 if ev else 1.0)
            b = s.lines(x + 22, yy + 18, ls, SZ, color if ev else INK, bold=ev, mono=ev)
            s.lines(x + 22, b, ns, SZ, MUTED)
            yy += h + 6
        yy += 6
    return yy, at


def _press_figure(name, title, phase, wf, gf, notes):
    s = Svg()
    y = s.header(title, 'Left: order emerges from Win32 messages per control window. Right: one specified order per window, same on every host.')
    cw = (R - L - 16) / 2
    b1, at1 = _pr_column(s, L, y + 8, cw, 'Windows Forms', 'typical; position of focus and capture varies by control class', AMB, wf)
    b2, at2 = _pr_column(s, L + cw + 16, y + 8, cw, 'GUI.Forms', 'route_pointer; manifests/abi/interaction_order.json', ACC, gf)
    bottom = max(b1, b2) + 6
    s.rect(L + cw + 16, y + 8, cw, bottom - y - 8, BAND, LINE, 8, 1.0, at=at2)
    s.rect(L, y + 8, cw, bottom - y - 8, BAND, LINE, 8, 1.0, at=at1)
    y = bottom + 26
    for t in notes:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out(name, title)


@figure
def press_and_release():
    _press_figure('press-and-release.svg', 'One primary press: Windows Forms and GUI.Forms', 'press', WF_PRESS, GF_PRESS,
                  ['Windows Forms column: Microsoft\'s documented orders (mouse: MouseDown, Click, MouseClick, MouseUp; '
                   'focus by mouse: Enter, GotFocus, LostFocus, Leave, Validating, Validated).'])


@figure
def release_and_after():
    _press_figure('release-and-after.svg', 'The release that follows, and after dispatch', 'release', WF_RELEASE, GF_RELEASE,
                  ['GUI.Forms column: physical events, then derived events, then activation. Focus order from '
                   'SurfaceRoot::request_focus.'])


# ---------------------------------------------------------------- marks and frame bits
@figure
def marks_and_bits():
    s = Svg()
    y = s.header('What each kind of write owes a frame',
                 'A write records bits by kind. Settle turns them into owed work; each engine walks only its own bits. '
                 'Empty cell: nothing owed, nothing runs.')
    cols = [('resolve', AMB), ('layout', ACC), ('describe', ACC), ('present\nonly', GRN), ("hit\ntest", INK), ("semantics", INK)]
    rows = [('value or state look', 'invalidation::paint_only', [0, 0, 1, 0, 0, 0]),
            ('state mark: hover, focus, focus cue', 'invalidate_states', [0, 0, 2, 2, 0, 0]),
            ('what parts are made of: class, style, theme, font, colors', 'invalidation::content', [1, 0, 1, 0, 0, 0]),
            ('size or text', 'invalidation::bounds, text_content', [0, 1, 1, 0, 1, 1]),
            ('enabled', 'invalidation::enabled', [0, 0, 1, 0, 1, 1]),
            ('focus', 'invalidation::focus', [0, 0, 1, 0, 0, 1]),
            ('focusability', 'invalidation::focusability', [0, 0, 0, 0, 1, 1]),
            ('transition step, ambient frame, engine input', 'mark_present_again', [0, 0, 0, 1, 0, 0])]
    CW = 66
    CX0 = R - 6 * CW
    LW = CX0 - L - 16
    hy = y + 14
    for c, (name, col) in enumerate(cols):
        ls = name.split('\n')
        s.lines(CX0 + c * CW + CW / 2, hy + 18 + (2 - len(ls)) * LH, ls, SZ, col, 'middle', True)
    ry = hy + 2 * LH + 16
    s.poly([(L, ry - 6), (R, ry - 6)], LINE, 1.2, None, False, False)
    for r, (what, sym, cells) in enumerate(rows):
        wl = wrap(what, LW - 12, SZ, True)
        sl = wrap(sym, LW - 12, SZ, False, True)
        h = (len(wl) + len(sl)) * LH + 14
        if r % 2 == 0:
            s.rect(L, ry, R - L, h, BAND, BAND, 4, 0)
        b = s.lines(L + 12, ry + 20, wl, SZ, INK, bold=True)
        s.lines(L + 12, b, sl, SZ, MUTED, mono=True)
        cy = ry + h / 2
        for c, v in enumerate(cells):
            cx = CX0 + c * CW + CW / 2
            col = cols[c][1]
            if v == 1:
                s.circle(cx, cy, 8, col)
            if v == 2:
                s.circle(cx, cy, 7.5, WHITE, col, 2)
        if r == 1:
            s.text(CX0 + 3 * CW, cy + 5, 'or', SZ, MUTED, 'middle')
        ry += h
    y = ry + 28
    y = s.para(L, y, 'Columns: resolve sets resolve_owed; layout is measure and arrange; describe sets describe_owed; '
               'present only sets present_owed; hit test is a flag; semantics is a generation.') + 6
    for t in ['Hollow: decided once at settle from final state. Outcomes: nothing; a remembered picture for that state '
              'made current (present only); or a paint mark (describe).',
              'describe: control paint routine runs once and its picture is kept. present only: picture recorded again '
              'from retained specification; routine not run.',
              'A control not shown defers its description until shown.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('marks-and-bits.svg', 'What each kind of write owes a frame')


# ---------------------------------------------------------------- seven layers
LAYERS = [
    ('INSTANTIATION', 'things come to exist', None,
     ['form document', 'program code', 'controls: anatomy, states, logic', 'tracker Record per control', 'attach to a root', 'one native window'],
     ['one HWND per control', 'new Control(), CreateHandle']),
    ('INTERACTION', 'things are done to them', 'loops',
     ['native entries', 'one dispatch, to completion', 'posted work', 'timers', 'property writes', 'marks recorded, by kind'],
     ['WndProc per control', 'message queue; sent messages nest']),
    ('EVALUATION', 'what that means is decided', 'loops',
     ['settle: marks merge, state decided once', 'layout: what is dirty', 'theme engine: part plans'],
     ['layout at each write', 'unless SuspendLayout is held']),
    ('ACQUISITION', 'information is gathered', 'loops',
     ['resolver renews resolved state', 'control reads its look there', 'presenter gathers kept products'],
     ['none', 'SystemColors, fonts, VisualStyleRenderer read at paint']),
    ('PRODUCTION', 'drawing is yielded, as data', 'triggered',
     ['describe: paint routine, once', 'retained specification', 'picture per control: paint list', 'window plan', 'exact region'],
     ['OnPaint draws now', 'through Graphics, from live state']),
    ('GENERATION', 'pixels are made', 'follows',
     ['select items from plan', 'blitters: fill, pixels, coverage', 'generators: shape, gradient, shadow, glyphs', 'no control code'],
     ['GDI+ or GDI', 'inside that same OnPaint call']),
    ('EMISSION', 'pixels reach a screen', 'managed',
     ['window raster to OS', 'receipt: revision presented', 'live-surface buffers', 'inventory or display pacing', 'goes out opaque'],
     ['update region per HWND', 'optional DoubleBuffered blit; DWM composes']),
]
TAGCOL = {'loops': ACC, 'triggered': GRN, 'follows': GRN, 'managed': PUR}


def _layers_figure(name, title, sub, layers, notes):
    s = Svg()
    y = s.header(title, sub)
    LW = 150
    cx0, cx1 = L + LW, R - 12
    y += 8
    for lname, lsub, tag, chips, wf in layers:
        at = len(s.items)
        top = y
        s.text(L + 12, y + 24, lname, SZ, INK, bold=True)
        b = s.para(L + 12, y + 24 + LH, lsub, LW - 24)
        if tag:
            b = s.lines(L + 12, b + 4, [tag], SZ, TAGCOL[tag], bold=True)
        # chips, wrapped into rows
        cx, cy = cx0, y + 12
        for c in chips:
            w = tw(c) + 18
            if cx + w > cx1:
                cx, cy = cx0, cy + 34
            s.rect(cx, cy, w, 26, WHITE, ACC, 5, 1.2)
            s.text(cx + w / 2, cy + 18, c, SZ, INK, 'middle')
            cx += w + 8
        wy = cy + 26 + 24
        wy = s.para(cx0, wy, 'Windows Forms: ' + wf[0], cx1 - cx0, SZ, AMB, True)
        wy = s.para(cx0, wy, wf[1], cx1 - cx0, SZ, MUTED)
        bottom = max(b, wy) - 4
        s.rect(L, top, R - L, bottom - top, BAND, LINE, 8, 1.0, at=at)
        s.poly([(cx0 - 12, top + 10), (cx0 - 12, bottom - 10)], LINE, 1.0, None, False, False)
        y = bottom + 10
    y += 16
    for t in notes:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out(name, title)


@figure
def seven_layers():
    _layers_figure('seven-layers.svg', 'GUI.Forms layers 1 to 4, beside Windows Forms',
                   'From a thing coming to exist to its look being known. Under each layer: what Windows Forms has at the same point.',
                   LAYERS[:4],
                   ['loops: per event, with no frame.',
                    'Windows Forms lines from general knowledge of that framework.'])


@figure
def seven_layers_output():
    _layers_figure('seven-layers-output.svg', 'GUI.Forms layers 5 to 7, beside Windows Forms',
                   'From drawing as data to pixels on a screen. Under each layer: what Windows Forms has at the same point.',
                   LAYERS[4:],
                   ['triggered: when a host entry\'s damage collection finds work owed. follows: draws that region from kept '
                    'pictures. managed: by host and by pacing, never by application code.',
                    'Windows Forms lines from general knowledge of that framework.'])


# ---------------------------------------------------------------- inventory pacing
FREE, WRI, GRA, PRE, BLK = '#ffffff', '#cfe0ff', '#ffe2a8', '#bfe6c8', '#f3d6d6'
T6 = 100 / 6


def _legend(s, y, items, x0=L, x1=R):
    """Swatches with names, wrapped into rows; returns the y below."""
    x = x0
    for name, col in items:
        w = 18 + 8 + tw(name) + 22
        if x + w > x1 + 22:
            x, y = x0, y + 24
        s.rect(x, y - 12, 18, 14, col, LINE, 2, 1.0)
        s.text(x + 26, y, name, SZ, INK)
        x += w
    return y + 14


def _strip(s, y, title, sub, tmax, rows, screen, ticks, blocked, note):
    X0, X1 = L + 84, R - 14
    sc = (X1 - X0) / tmax
    s.text(L, y + 16, title, SZ, INK, bold=True)
    y = s.para(L, y + 16 + LH, sub, R - L) + 4
    ty = y + 4
    s.text(X0 - 10, ty, 'tick, ms', SZ, MUTED, 'end')
    for tk in ticks:
        s.text(X0 + tk * sc, ty, f'{tk:.1f}'.replace('.0', ''), SZ, MUTED, 'middle')
    ry = ty + 10
    names = list(rows.keys()) + ['on screen']
    by = ry + len(names) * 30
    for tk in ticks:
        x = X0 + tk * sc
        s.poly([(x, ry - 2), (x, by + 22)], INK, 1.0, '3 3', False, False)
    for r, name in enumerate(names):
        yy = ry + r * 30
        s.text(X0 - 10, yy + 18, name, SZ, MUTED, 'end')
        if name == 'on screen':
            for (a, b, g) in screen:
                s.rect(X0 + a * sc, yy + 2, (b - a) * sc, 22, '#eef1f4', INK, 2, 1.0)
                s.text(X0 + (a + b) / 2 * sc, yy + 18, g, SZ, INK, 'middle', True)
        else:
            s.rect(X0, yy + 2, X1 - X0, 22, FREE, LINE, 2, 0.8, check=False)
            for (a, b, st, g) in rows[name]:
                col = {'w': WRI, 'g': GRA, 'p': PRE}[st]
                s.rect(X0 + a * sc, yy + 2, (b - a) * sc, 22, col, LINE, 2, 0.8, check=False)
                if (b - a) * sc > 24:
                    s.text(X0 + (a + b) / 2 * sc, yy + 18, g, SZ, INK, 'middle')
    s.text(X0 - 10, by + 16, 'producer', SZ, MUTED, 'end')
    s.rect(X0, by + 2, X1 - X0, 18, WHITE, WHITE, 2, 0, check=False)
    for (a, b) in blocked:
        s.rect(X0 + a * sc, by + 2, (b - a) * sc, 18, BLK, LINE, 2, 0.8, check=False)
    return s.para(L, by + 46, note, R - L)


def _inventory_header(s, title):
    y = s.header(title, 'Each buffer is always in one state, held by one side: free → writing → granted → presenting → free. '
                 'Producer is bounded by free buffers, never by a clock.')
    return _legend(s, y + 12, [('free', FREE), ('writing (producer holds)', WRI), ('granted (published, waits for a tick)', GRA),
                               ('presenting (window holds)', PRE), ('producer waits: refused a buffer, or held by its pacer', BLK)])


@figure
def inventory():
    s = Svg()
    T = T6
    y = _inventory_header(s, 'GUI.Forms inventory: buffers pace a producer')
    y = _strip(s, y + 14, 'Inventory, slow producer', '24 ms per frame, 60 Hz display; three buffers', 125,
               {'buffer A': [(0, 2 * T, 'p', 'g1'), (48, 72, 'w', 'g4'), (72, 5 * T, 'g', 'g4'), (5 * T, 100, 'p', 'g4'), (120, 125, 'w', 'g7')],
                'buffer B': [(0, 24, 'w', 'g2'), (24, 2 * T, 'g', 'g2'), (2 * T, 50, 'p', 'g2'), (72, 96, 'w', 'g5'), (96, 100, 'g', 'g5'), (100, 125, 'p', 'g5')],
                'buffer C': [(24, 48, 'w', 'g3'), (48, 50, 'g', 'g3'), (50, 5 * T, 'p', 'g3'), (96, 120, 'w', 'g6'), (120, 125, 'g', 'g6')]},
               [(0, 2 * T, 'g1'), (2 * T, 50, 'g2'), (50, 5 * T, 'g3'), (5 * T, 100, 'g4'), (100, 125, 'g5')],
               [T, 2 * T, 50, 4 * T, 5 * T, 100, 7 * T], [],
               'Producer never waits: a buffer is always free when it finishes. Two of every three refreshes show a new frame: about 40 a second.')
    y = _strip(s, y + 14, 'Display pacing, same producer', 'one frame in flight: next frame starts once last one was shown', 125,
               {'buffer A': [(0, 2 * T, 'p', 'g1'), (2 * T, 2 * T + 24, 'w', 'g3'), (2 * T + 24, 4 * T, 'g', 'g3'), (4 * T, 100, 'p', 'g3'), (100, 124, 'w', 'g5')],
                'buffer B': [(0, 24, 'w', 'g2'), (24, 2 * T, 'g', 'g2'), (2 * T, 4 * T, 'p', 'g2'), (4 * T, 4 * T + 24, 'w', 'g4'), (4 * T + 24, 100, 'g', 'g4'), (100, 125, 'p', 'g4')],
                'buffer C': []},
               [(0, 2 * T, 'g1'), (2 * T, 4 * T, 'g2'), (4 * T, 100, 'g3'), (100, 125, 'g4')],
               [T, 2 * T, 50, 4 * T, 5 * T, 100, 7 * T], [(24, 2 * T), (2 * T + 24, 4 * T), (4 * T + 24, 100)],
               'Producer waits (red) for each frame to be shown. One new frame every second refresh: 30 a second. Shortest time from input to screen.')
    y += 14
    y = s.para(L, y, 'Measured on a market board, both pacings side by side: 60 and 60 frames a second at normal priority; '
               'at background priority 25 shown under display pacing, 44 under inventory.', R - L, SZ, INK) + 6
    y = s.para(L, y, 'Timelines are computed from slot rules in src/core/live_surface/slots/live_surface_slots.hpp, not captured from a run.')
    s.h = y - 6
    s.out('inventory.svg', 'GUI.Forms inventory pacing: a slow producer under inventory and under display pacing')


@figure
def inventory_fast_producer():
    s = Svg()
    T = T6
    y = _inventory_header(s, 'GUI.Forms inventory: a fast producer')
    y = _strip(s, y + 14, 'Inventory, fast producer', '5 ms per frame, 60 Hz display; three buffers: at most two ahead', 50,
               {'buffer A': [(0, T, 'p', 'g1'), (T, T + 5, 'w', 'g4'), (T + 5, 2 * T, 'g', 'g4'), (2 * T, 2 * T + 5, 'w', 'g6'), (2 * T + 5, 50, 'g', 'g6')],
                'buffer B': [(0, 5, 'w', 'g2'), (5, T, 'g', 'g2'), (T + 5, T + 10, 'w', 'g5'), (T + 10, 2 * T, 'g', 'g5'), (2 * T, 50, 'p', 'g5')],
                'buffer C': [(5, 10, 'w', 'g3'), (10, T, 'g', 'g3'), (T, 2 * T, 'p', 'g3'), (2 * T + 5, 2 * T + 10, 'w', 'g7'), (2 * T + 10, 50, 'g', 'g7')]},
               [(0, T, 'g1'), (T, 2 * T, 'g3'), (2 * T, 50, 'g5')],
               [T, 2 * T, 50], [(10, T), (T + 10, 2 * T), (2 * T + 10, 50)],
               'With two frames granted and one presenting, try_acquire_write returns an empty lease. A tick takes newest (g3), '
               'retires g2 unshown and g1; its wake releases producer.')
    y += 14
    for t in ['At a tick, presenter takes newest granted frame and retires every other granted or presenting buffer. A frame '
              'retired unshown (g2, g4 above) is counted in skipped_frames; its damage is already in presenter\'s region.',
              'Every buffer carries generation it holds: a late retirement of an older frame cannot free a newer one, and a '
              'producer taking a buffer knows how stale it is and copies only what changed since (buffer age).',
              'Free buffers are a bitmask: reserving is a count-trailing-zeros, not a scan. A producer refused is never '
              'blocked: it waits on connect_presented_wake. State machine is declared in live_surface_slots.ic.toml and model-checked.',
              'Same design as STXlib I/O buffering: explicit ownership states, refusal as a state, grant and retire, free '
              'slots as a bitmask, work bounded by inventory and not by latency.',
              'Timelines are computed from slot rules, not captured from a run.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('inventory-fast-producer.svg', 'GUI.Forms inventory pacing: a fast producer, refused and released')



# ---------------------------------------------------------------- theme, control, resolver, presenter
LOOK_LEGEND = ('Every line starts at whoever names and ends at what it names. Solid: writes or creates. Dashed: reads. '
               'Stores (rule tables, Record, resolved state) name nothing.')


@figure
def look_hierarchy():
    s = Svg()
    y = s.header('GUI.Forms: theme, form and control', LOOK_LEGEND)
    y = s.begin_band(y + 8, 'SPECIFICATION', 'theme: how things look; form: what exists; neither names the other')
    y = s.para(L + 12, y + 6, 'THEME: later layer overrides earlier; within a layer, specificity (ID, class and state, type and part)',
               R - L - 24, SZ, AMB, True) - 6
    chain = ['built-in', 'library pack', 'project theme', 'user theme', 'inline code']
    x = L + 12
    last = None
    for k, n in enumerate(chain):
        w = tw(n, SZ, True) + 18
        b = s.node(x, y, w, n, [], AMB, 34, sw=1.4)
        if k:
            s.writes([(x - 17, y + 17), (x - 1, y + 17)], AMB)
        last = b
        x += w + 18
    ry = y + 34 + 30
    form = s.node(L + 12, ry, 330, 'FORM, program code', ['what exists: type, ID, classes, inline style'], ACC)
    rt = s.node(R - 12 - 200, ry, 200, 'rule tables', ['compiled, per part'], AMB, form.h)
    s.writes([(last.cx, last.b), (last.cx, rt.y)], AMB)
    sb = s.end_band(form.b + 12)
    iy = sb + 44
    y = s.begin_band(iy, 'INSTANTIATION', 'one window: a retained tree; each control carries a tracker Record', w=R - L)
    cw = 228
    rx = R - 32 - cw
    win = s.node(L + 12, y, cw, 'WINDOW, its root', ['theme in force, media facts, activity, scale; settles'], INK)
    con = s.node(rx, y, cw, 'CONTAINER', ['a control; lays out its children'], ACC, win.h)
    r2 = win.b + 3 * LH + 12
    rec = s.node(L + 12, r2, cw, 'its tracker RECORD', ['own · granted · style marks · layout · parts slot'], PUR)
    ctl = s.node(rx, r2, cw, 'CONTROL', ['anatomy, parts, states, values, its own logic'], ACC, rec.h)
    ib = s.end_band(rec.b + 14)
    # lines inside the band
    s.writes([(win.r, win.cy), (con.x, win.cy)], INK)
    s.label((win.r + con.x) / 2, win.cy - 8, 'owns its tree', INK, 'middle', bg=BAND)
    s.writes([(con.x + 24, con.b), (con.x + 24, ctl.y)], ACC)
    s.labels(con.x + 14, con.b + 22, ['grants values', 'and room'], ACC, 'end', bg=BAND)
    s.reads([(con.r - 24, con.b), (con.r - 24, ctl.y)], ACC)
    s.label(con.r - 34, con.b + 31, 'reads desired room', ACC, 'end', bg=BAND)
    s.writes([(ctl.x, ctl.cy + 8), (rec.r, ctl.cy + 8)], ACC)
    s.label((rec.r + ctl.x) / 2, ctl.cy, 'writes', ACC, 'middle', bg=BAND)
    # program code creates controls
    gy = sb + 22
    s.writes([(form.r - 30, form.b), (form.r - 30, gy), (R - 8, gy), (R - 8, ctl.cy - 12), (ctl.r, ctl.cy - 12)], ACC)
    s.label(R - 16, gy - 7, 'instantiates', ACC, 'end')
    y = ib + 28
    for t in ['Checked by tools/check_layers.py against manifests/layers.toml: theme and tracker name no control; resolver '
              'names every layer. Upward pairs that remain are named exceptions (E1 control and its root, E2 window back '
              'link, E7 theme declarations).',
              'Windows Forms has no such layers: a control owns a handle, paints itself in OnPaint from live state, and reads '
              'system colors or VisualStyleRenderer directly.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('look-hierarchy.svg', 'GUI.Forms: theme, form and control')


STATE_TITLE = 'style place · recipe per part and state · plan per part · font · clarity · activity reading'
STATE_SUB = 'reached through product::part_recipe, part_plan, part_font, canvas_look'


@figure
def look_resolver():
    s = Svg()
    y = s.header('GUI.Forms resolver: the state it renews', LOOK_LEGEND)
    y = s.begin_band(y + 8, 'SPECIFICATION', 'the theme, compiled', hw=200)
    rt = s.node(R - 12 - 200, y - 26, 200, 'rule tables', ['compiled, per part'], AMB)
    sb = s.end_band(max(rt.b, y) + 12)
    iy = sb + 40
    y = s.begin_band(iy, 'INSTANTIATION')
    cw = 228
    win = s.node(L + 12, y, cw, 'WINDOW, its root', ['theme in force, media facts, activity, scale; settles'], INK)
    ctl = s.node(R - 32 - cw, y, cw, 'CONTROL', ['anatomy, parts, states, values, its own logic'], ACC, win.h)
    ib = s.end_band(win.b + 12)
    sy = ib + 4 * LH + 22
    y = s.begin_band(sy, 'RESOLVED STATE')
    sx, sw_ = 222, 236
    stn = s.node(sx, y + 10, sw_, STATE_TITLE, [STATE_SUB], PUR)
    stb = s.end_band(stn.b + 12)
    ay = stb + 44
    y = s.begin_band(ay, 'ACCUMULATION')
    rv = s.node(sx, y + 10, sw_, 'RESOLVER', ['oversees state update', 'transparent state engine: renews what others query'], AMB)
    ab = s.end_band(rv.b + 12)
    # resolver reads the window's facts
    lx = 180
    s.reads([(rv.x, rv.cy), (lx, rv.cy), (lx, win.b)], AMB)
    s.labels(lx - 8, stn.y + 18, wrap('reads media facts, activity, text scale, theme in force', lx - 8 - L - 14), AMB, 'end', bg=BAND)
    # resolver reads the control's facts
    cx_ = ctl.r - 30
    s.reads([(rv.r, rv.cy - 12), (cx_, rv.cy - 12), (cx_, ctl.b)], AMB)
    s.labels(cx_ - 8, stn.y + 18, wrap('reads own facts, content marks, place among ancestors', cx_ - 8 - stn.r - 14), AMB, 'end', bg=BAND)
    # resolver reads the rules
    s.reads([(rv.r, rv.cy + 12), (R - 8, rv.cy + 12), (R - 8, rt.cy), (rt.r, rt.cy)], AMB)
    s.label(R - 16, sb + 25, 'reads rules, in cascade order', AMB, 'end')
    # resolver writes resolved state
    s.writes([(rv.cx, rv.y), (rv.cx, stn.b)], AMB)
    s.label(rv.cx + 10, stb + 27, 'writes (renews)', AMB, bold=True)
    # window and control read it
    wx = win.r - 24
    s.reads([(wx, win.b), (wx, stn.y)], INK)
    s.labels(wx + 10, ib + 20, ['reads activity', 'reading at settle'], INK)
    kx = stn.r - 24
    s.reads([(kx, ctl.b), (kx, stn.y)], ACC)
    s.labels(kx + 10, ib + 20, wrap('reads recipes, plans, fonts for its parts: its look, only here', cx_ - kx - 30), ACC)
    y = ab + 28
    for t in ['Resolved state is kept per control in its Record: tracker storage, ranked above control. Data returns to a '
              'control without the control depending on resolver: results are written into its Record and read from there. '
              'product:: calls are declared beside Control and defined in resolver code.',
              'Accumulation is part of no visible structure; it may name every layer above.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('look-resolver.svg', 'GUI.Forms resolver: what it reads, and the resolved state it renews')


@figure
def look_presenter():
    s = Svg()
    y = s.header('GUI.Forms presenter: from resolved state to pixels', LOOK_LEGEND)
    y = s.begin_band(y + 8, 'INSTANTIATION', 'retained per control', hw=200)
    ctl = s.node(R - 12 - 300, y - 26, 300, 'CONTROL', ['anatomy, parts, states, values; its retained specification'], ACC)
    ib = s.end_band(max(ctl.b, y) + 12)
    sy = ib + 30
    y = s.begin_band(sy, 'RESOLVED STATE')
    stn = s.node(L + 12, y + 4, 360, STATE_TITLE, [STATE_SUB], PUR)
    stb = s.end_band(stn.b + 12)
    ay = stb + 3 * LH + 22
    y = s.begin_band(ay, 'ACCUMULATION')
    rv = s.node(L + 150, y - 26, 150, 'RESOLVER', ['oversees state update'], AMB)
    pr = s.node(R - 12 - 320, y - 26, 320, 'PRESENTER', ['oversees painting; walks what is owed', 'ThemeEngine draws each part from its plan',
                                                     'keeps composites per control'], GRN)
    ab = s.end_band(max(rv.b, pr.b) + 12)
    dy = ab + 3 * LH + 26
    y = s.begin_band(dy, 'DISPLAY')
    pic = s.node(L + 140, y - 26, 170, 'picture per control', [], INK, 40)
    plan = s.node(pic.r + 30, y - 26, 140, 'window plan', [], INK, 40)
    pix = s.node(plan.r + 30, y - 26, R - 12 - plan.r - 30, 'pixels', [], INK, 40)
    s.writes([(pic.r, pic.cy), (plan.x, pic.cy)], INK)
    s.writes([(plan.r, pic.cy), (pix.x, pic.cy)], INK)
    db = s.end_band(pic.b + 12)
    # resolver writes, presenter reads
    s.writes([(rv.cx, rv.y), (rv.cx, stn.b)], AMB)
    s.label(rv.cx - 10, stb + 27, 'writes (renews)', AMB, 'end', bold=True)
    px1 = pr.x + 24
    s.reads([(px1, pr.y), (px1, stn.b)], GRN)
    s.labels(px1 + 10, stb + 20, ['reads plan and recipe', 'of each part it draws'], GRN)
    px2 = pr.r - 30
    s.reads([(px2, pr.y), (px2, ctl.b)], GRN)
    s.labels(px2 - 10, stn.y + 16, wrap('reads retained specification: parts in paint order, covers, commands', px2 - 10 - stn.r - 16), GRN, 'end', bg=BAND)
    px3 = pr.r - 60
    s.writes([(px3, pr.b), (px3, ab + 62), (pic.cx, ab + 62), (pic.cx, pic.y)], GRN)
    s.labels((pic.cx + px3) / 2, ab + 24, ['writes pictures; old against', 'new gives exact region'], GRN, 'middle')
    y = db + 28
    for t in ['Parts slot is filled by a control\'s paint routine, run by its root at describe. Presenter box from '
              'run_present_engine and theme engine header.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('look-presenter.svg', 'GUI.Forms presenter: reads resolved state and retained specification, writes pictures')



# ---------------------------------------------------------------- live surface
LS_SUB = LEGEND + ' The pool names nothing: no callbacks into producer or window code, no tree, no input.'
LS_POOL_SUB = '2 to 8 buffers, default 3; premultiplied BGRA8; whole frames only'
BUF = {'written': ('being written', ['generation 43, write lease held']),
       'granted': ('granted', ['generation 42, waits for a tick']),
       'presenting': ('presenting', ['generation 41, on screen']),
       'record': ('presentation record', ['generation shown, display timing'])}


def _pool_row(s, y, order):
    xs = [(L + 12, 150), (L + 172, 150), (L + 332, 140), (L + 482, 146)]
    boxes = {}
    h = 0
    for k in order:
        t, sub = BUF[k]
        h = max(h, len(wrap(t, 128, SZ, True)) * 18 + sum(len(wrap(x_, 128)) for x_ in sub) * LH + 12)
    for (x, w), k in zip(xs, order):
        t, sub = BUF[k]
        boxes[k] = s.node(x, y, w, t, sub, PUR, h)
    return boxes


@figure
def live_surface():
    s = Svg()
    y = s.header('GUI.Forms live surface: producer and buffer pool', LS_SUB)
    y = s.begin_band(y + 8, 'PRODUCER', 'its own thread; never blocks, never sleeps')
    ws = [(L + 12, 170), (L + 192, 120), (L + 322, 150), (L + 482, 146)]
    items = [('try_acquire_write()', ['empty lease: no buffer free'], True), ('write changed pixels', ['rest equals previous frame'], False),
             ('publish(damage)', ['one whole frame'], True), ('LiveSurfacePacer', ['wait_for_frame · display_time · idle / arm'], True)]
    h = max(len(wrap(t, w - 18, SZ, True, m)) * 18 + sum(len(wrap(x_, w - 18)) for x_ in sub) * LH + 12
            for (x, w), (t, sub, m) in zip(ws, items))
    pb = [s.node(x, y, w, t, sub, ACC, h, mono=m) for (x, w), (t, sub, m) in zip(ws, items)]
    s.writes([(pb[0].r, pb[0].cy), (pb[1].x, pb[0].cy)], ACC)
    s.writes([(pb[1].r, pb[0].cy), (pb[2].x, pb[0].cy)], ACC)
    bb = s.end_band(pb[0].b + 12)
    qy = bb + 110
    y = s.begin_band(qy, 'LIVE SURFACE', LS_POOL_SUB, at_bottom=True)
    q = _pool_row(s, y, ['written', 'granted', 'presenting', 'record'])
    lb = s.end_band(q['written'].b + 12)
    # lines: producer -> pool
    g = bb + 22
    x1 = pb[0].x + 30
    s.writes([(x1, pb[0].b), (x1, q['written'].y)], ACC)
    s.labels(x1 + 8, g, ['takes a', 'free buffer'], ACC)
    x2 = pb[1].x + 50
    s.writes([(x2, pb[1].b), (x2, qy - 22), (q['written'].r - 26, qy - 22), (q['written'].r - 26, q['written'].y)], ACC)
    s.labels(x2 + 8, g, ['writes', 'pixels'], ACC)
    x3 = pb[2].x + 30
    s.writes([(x3, pb[2].b), (x3, qy - 10), (q['granted'].r - 30, qy - 10), (q['granted'].r - 30, q['granted'].y)], ACC)
    s.labels(x3 + 8, g, ['grants it: frame', 'is published'], ACC)
    x4 = pb[3].r - 20
    s.reads([(x4, pb[3].b), (x4, q['record'].y)], ACC)
    s.labels(x4 - 8, g + 2 * LH + 6, ['reads generation', 'shown and', 'display timing'], ACC, 'end')
    y = lb + 26
    for t in ['Each buffer: free → being written → granted → presenting → free.',
              'Inventory pacing (default): producer starts whenever a buffer is free; up to 2 frames ahead of screen with three '
              'buffers; an untaken frame stays granted until next tick.',
              'Display pacing: producer starts once its last frame was shown (or after one and a half refreshes); one frame in '
              'flight; a newer frame replaces an untaken one.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('live-surface.svg', 'GUI.Forms live surface: a producer, its buffer pool, and what each side names')


@figure
def live_surface_window():
    s = Svg()
    y = s.header('GUI.Forms live surface: buffer pool and window', LS_SUB)
    y = s.begin_band(y + 8, 'LIVE SURFACE', LS_POOL_SUB)
    q = _pool_row(s, y, ['presenting', 'granted', 'written', 'record'])
    qb = s.end_band(q['presenting'].b + 12)
    wy = qb + 100
    y = s.begin_band(wy, 'WINDOW')
    ctl = s.node(L + 12, y, 140, 'CONTROL', ['draw_live_surface in on_paint; registered once; not described per frame'], INK)
    tick = s.node(L + 232, y, 200, 'present tick', ['acquire_for_presentation: newest frame and its region'], GRN)
    rep = s.node(R - 12 - 176, y, 176, 'report', ['notify_presented (generation, timing)'], GRN, tick.h)
    r2 = max(ctl.b, tick.b) + 30
    place = s.node(tick.x, r2, tick.w, 'place', ['destination; clip minus what is drawn above it'], GRN)
    copy = s.node(rep.x, r2, rep.w, 'copy', ['changed rows, if promised opaque; else blended'], GRN, place.h)
    s.writes([(ctl.r, ctl.y + 30), (tick.x, ctl.y + 30)], INK)
    s.label((ctl.r + tick.x) / 2, ctl.y + 22, 'registers', INK, 'middle', bg=BAND)
    s.writes([(tick.cx, tick.b), (tick.cx, place.y)], GRN)
    s.writes([(place.r, place.cy), (copy.x, place.cy)], GRN)
    s.writes([(copy.cx, copy.y), (copy.cx, rep.b)], GRN)
    wb = s.end_band(max(ctl.b, copy.b) + 12)
    dy = wb + 44
    y = s.begin_band(dy, 'DISPLAY')
    ras = s.node(copy.x, y - 26, copy.w, 'window raster', ['then what is above is repainted'], INK)
    scr = s.node(tick.x + 40, y - 26, 140, 'screen', [], INK, ras.h)
    s.writes([(ras.x, ras.cy), (scr.r, ras.cy)], INK)
    db = s.end_band(ras.b + 12)
    s.writes([(copy.r - 30, copy.b), (copy.r - 30, ras.y)], GRN)
    s.label(copy.r - 38, wb + 27, 'copies rows', GRN, 'end')
    # window -> pool
    g = qb + 22
    t1 = tick.x + 22
    s.writes([(t1, tick.y), (t1, wy - 22), (q['presenting'].x + 40, wy - 22), (q['presenting'].x + 40, q['presenting'].b)], GRN)
    s.labels(q['presenting'].x + 48, g, ['retires older,', 'frees buffers'], GRN)
    t2 = q['granted'].r - 30
    s.reads([(t2, tick.y), (t2, q['granted'].b)], GRN)
    s.labels(t2 + 8, g, ['reads newest frame,', 'takes its region'], GRN)
    t3 = rep.r - 20
    s.writes([(t3, rep.y), (t3, q['record'].b)], GRN)
    s.labels(t3 - 8, g + 2 * LH + 6, ['writes generation shown', 'and display timing'], GRN, 'end')
    y = db + 26
    for t in ['Window: UI thread; per present tick, per registered surface.',
              'Drawn above a live surface and kept: overlay-plane controls, overlay attachments, and controls painted after it '
              'in tree order. A skipped frame\'s damage is folded into next one taken.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('live-surface-window.svg', 'GUI.Forms live surface: what the window reads from the pool and writes back')



# ---------------------------------------------------------------- surfaces: three producers, one route
@figure
def unified_surface():
    s = Svg()
    y = s.header('GUI.Forms surfaces: three producers, one route',
                 'A surface is a rectangle of a window drawn off its UI thread and shown by copying finished frames. ' + LEGEND)
    y = s.begin_band(y + 8, 'PRODUCERS', 'off a window\'s UI thread')
    items = [('raw producer', ['application code on its thread', 'writes pixels', 'no input, no theme']),
             ('sub-surface', ['GUI.Forms control tree, own thread', 'own marks, layout, paint, dispatcher', 'shows its window\'s theme']),
             ('content surface program', ['a program\'s own engine, on a thread', 'own fonts and look', 'stop token; abandoned after a grace'])]
    items = [(t, ['; '.join(sub)]) for t, sub in items]
    w = (R - L - 24 - 2 * 8) / 3
    h = max(len(wrap(t, w - 18, SZ, True)) * 18 + sum(len(wrap(x_, w - 18)) for x_ in sub) * LH + 12 for t, sub in items)
    pr = [s.node(L + 12 + i * (w + 8), y, w, t, sub, ACC, h) for i, (t, sub) in enumerate(items)]
    pb = s.end_band(pr[0].b + 12)
    ly = pb + 66
    y = s.begin_band(ly, 'LIVE SURFACE', 'one buffer pool per surface; names nothing', hw=130)
    pool = s.node(L + 160, ly + 12, 260, 'LiveSurface', ['2 to 8 buffers · whole frames with damage · inventory or display pacing · sized in device pixels'], PUR)
    lb = s.end_band(max(pool.b, y) + 12)
    wy = lb + 64
    y = s.begin_band(wy, 'WINDOW')
    host = s.node(L + 12, y, 190, 'host control', ['SubSurfaceHost or ContentSurface, or any control drawing a live surface; registered once, not described per frame'], INK)
    tick = s.node(L + 212, y, 210, 'present tick', ['takes newest frame; places it; copies rows; what is drawn above is kept and repainted over a new frame'], GRN, host.h)
    svc = s.node(L + 432, y, R - 12 - L - 432, 'surface services', ['size, scale and content epoch · forwarded input · watchdog: stale, veil, caption (content surfaces) · semantics published for assistive technology'], GRN, host.h)
    s.writes([(host.r, host.cy), (tick.x, host.cy)], INK)
    wb = s.end_band(max(host.b, tick.b, svc.b) + 12)
    dy = wb + 44
    y = s.begin_band(dy, 'DISPLAY')
    ras = s.node(tick.x, y - 26, tick.w, 'window raster, then screen', [], INK, 40)
    db = s.end_band(ras.b + 12)
    s.writes([(tick.cx, tick.b), (tick.cx, ras.y)], GRN)
    s.label(tick.cx + 8, wb + 27, 'copies rows', GRN)
    # producers publish into the pool
    g = pb + 50
    s.labels(pr[1].x + 22, pb + 18, ['each publishes', 'whole frames'], ACC, 'end')
    for i, p in enumerate(pr):
        px = p.x + 30 if i < 3 else p.x + 20
        tx = min(max(px, pool.x + 20), pool.r - 20)
        s.writes([(px, p.b), (px, g), (tx, g), (tx, pool.y)] if px != tx else [(px, p.b), (px, pool.y)], ACC)
    # services and producers
    bx = pr[2].x + pr[2].w / 2
    s.writes([(bx, pr[2].b), (bx, svc.y)], ACC)
    ax = svc.r - 20
    s.writes([(ax, svc.y), (ax, pr[2].b)], GRN)
    s.labels(ax - 8, lb + 20, wrap('writes size, scale, epoch; forwards input', ax - bx - 22), GRN, 'end')
    s.labels(ax - 8, ly + 26, wrap('returns unhandled keys; publishes semantics, heartbeat (per kind)', ax - bx - 22), ACC, 'end', bg=BAND)
    # window reads and retires
    rx_, tx_ = tick.x + 50, tick.r - 30
    s.reads([(rx_, tick.y), (rx_, pool.b)], GRN)
    s.labels(rx_ - 8, lb + 20, ['reads newest', 'frame'], GRN, 'end')
    s.writes([(tx_, tick.y), (tx_, pool.b)], GRN)
    s.labels(tx_ - 8, lb + 20, ['retires older', 'frames'], GRN, 'end')
    y = db + 26
    for t in ['Window: UI thread; never waits for a producer.',
              'All three publish through a LiveSurface. Services differ by who is inside: foreign code gets a watchdog and '
              'abandonment; GUI.Forms\' own controls get a window\'s theme, ordered input and unhandled keys back.']:
        y = s.para(L, y, t) + 6
    y = s.para(L, y, 'Each kind keeps its own input rule and its own stop.', R - L, SZ, INK) + 6
    s.h = y - 6
    s.out('unified-surface.svg', 'GUI.Forms surfaces: three producers publish through one live surface to one window')


# ---------------------------------------------------------------- generation
@figure
def generation():
    s = Svg()
    y = s.header('GUI.Forms Generation: pictures and the window plan', LEGEND)
    y = s.begin_band(y + 8, 'PICTURES', 'one list per control per plane; written at describe; kept')
    kx, ky = L + 12, y
    chips = {}
    for nm, col in [('fill', GRN), ('pixels', GRN), ('coverage', GRN), ('shape', ACC), ('gradient', ACC), ('shadow', ACC),
                    ('glyphs', ACC), ('group', MUTED), ('clip shape', MUTED), ('live', PUR)]:
        w = tw(nm, SZ, True) + 22
        if kx + w > R - 12:
            kx, ky = L + 12, ky + 40
        chips[nm] = s.rect(kx, ky, w, 30, WHITE, col, 5, 1.6)
        s.text(kx + w / 2, ky + 20, nm, SZ, col if col != MUTED else INK, 'middle', True)
        kx += w + 8
    gr = chips['gradient']
    kp = s.node(gr.cx - 120, ky + 30 + 30, 300, 'keep policy', ['at write time: a shape, gradient or shadow becomes coverage or pixels once, or stays'], AMB)
    s.writes([(gr.cx, kp.y), (gr.cx, gr.b)], AMB)
    s.labels(kp.x - 10, kp.y + 18, wrap('shadows always; rectangles and lines never; budget with eviction', kp.x - L - 32), AMB, 'end', bg=BAND)
    y = s.para(L + 12, kp.b + 26, 'Straight through (green): already pixels or coverage. To generate (blue). Scopes (gray). '
               'Each item: box, clip, map; solid, replaces, covers.', R - L - 24)
    pb = s.end_band(y - 8)
    wy = pb + 44
    y = s.begin_band(wy, 'WINDOW PLAN', 'kept; updated only where a picture changed', at_bottom=True)
    items = [('items placed per plane, in drawing order', ['window device boxes; grids of cells find overlap']),
             ('level', ['items of one level share no pixel']),
             ('hidden', ['wholly inside covers of a later item, same group']),
             ('order', ['kind, then color or source: alike run together'])]
    w = (R - L - 24 - 3 * 8) / 4
    h = max(len(wrap(t, w - 18, SZ, True)) * 18 + sum(len(wrap(x_, w - 18)) for x_ in sub) * LH + 12 for t, sub in items)
    nodes = [s.node(L + 12 + i * (w + 8), y, w, t, sub, INK, h) for i, (t, sub) in enumerate(items)]
    wb = s.end_band(nodes[0].b + 12)
    x0 = nodes[0].x + 30
    s.reads([(x0, nodes[0].y), (x0, pb)], INK)
    s.label(x0 + 8, pb + 27, 'reads pictures that changed', INK)
    s.h = wb + 20
    s.out('generation.svg', 'GUI.Forms Generation: pictures, keep policy and the window plan')


@figure
def generation_kernels():
    s = Svg()
    y = s.header('GUI.Forms Generation: from the window plan to pixels',
                 'No control code, no theme lookup and no layout run here. ' + LEGEND)
    y = s.begin_band(y + 8, 'WINDOW PLAN', 'kept; updated only where a picture changed')
    pb = s.end_band(y + 2)
    fy = pb + 44
    y = s.begin_band(fy, 'FRAME', 'per host frame; region known beforehand', hw=130)
    nx = L + 160
    w = (R - 12 - nx - 2 * 16) / 3
    ga = s.node(nx, fy + 12, w, 'Gather', ['selects items under painted rectangles; skips hidden; asks live covers each frame'], GRN)
    gn = s.node(nx + w + 16, fy + 12, w, 'Generate', ['level by level; runs of one kind; a large level on a thread pool, bands of rows'], GRN, ga.h)
    rt = s.node(nx + 2 * (w + 16), fy + 12, w, 'route table', ['one kind, one route; all fifteen kinds to kernels; painter only where a kernel declines, and for groups'], GRN, ga.h)
    s.writes([(ga.r, ga.cy), (gn.x, ga.cy)], GRN)
    s.reads([(gn.r, ga.cy), (rt.x, ga.cy)], GRN)
    fb = s.end_band(max(ga.b, rt.b, y) + 12)
    s.reads([(ga.cx, ga.y), (ga.cx, pb)], GRN)
    s.label(ga.cx + 8, pb + 27, 'reads plan', GRN)
    ky = fb + 50
    y = s.begin_band(ky, 'KERNELS', 'stx_skia: stateless; validate, then write; no allocation in a blit')
    items = [('blitters', ['store · copy rows', 'blend pixels · blend coverage', 'unscaled, scaled, affine']),
             ('generators', ['coverage: rounded rectangle, stroke, line, path · gradient · blur · glyphs', 'into scratch a caller owns']),
             ('image painter', ['every raster from pixels;', 'map fixed, tap tables built once;', 'loops decide nothing']),
             ('clip', ['rectangle, rounded rectangle, or a shaped clip\'s coverage;', 'disjoint clips: threads without locks'])]
    w = (R - L - 24 - 3 * 8) / 4
    h = max(len(wrap(t, w - 18, SZ, True)) * 18 + sum(len(wrap(x_, w - 18)) for x_ in sub) * LH + 12 for t, sub in items)
    items = [(t, ['; '.join(x_.rstrip(';') for x_ in sub)]) for t, sub in items]
    h = max(len(wrap(t, w - 18, SZ, True)) * 18 + sum(len(wrap(x_, w - 18)) for x_ in sub) * LH + 12 for t, sub in items)
    ks = [s.node(L + 12 + i * (w + 8), y, w, t, sub, PUR, h) for i, (t, sub) in enumerate(items)]
    kb = s.end_band(ks[0].b + 12)
    s.writes([(gn.cx, gn.b), (gn.cx, ky)], GRN)
    s.label(gn.cx - 8, fb + 30, 'calls, one run of one kind per call', GRN, 'end')
    ry = kb + 44
    y = s.begin_band(ry, 'RASTER')
    ras = s.node(L + 200, ry + 10, 300, 'window raster', ['CPU, premultiplied BGRA8'], INK)
    rb = s.end_band(ras.b + 12)
    s.writes([(ras.cx, kb), (ras.cx, ras.y)], PUR)
    s.label(ras.cx + 8, kb + 27, 'writes pixels', PUR)
    y = rb + 26
    for t in ['Windows Forms draws inside OnPaint through GDI+. WPF renders a retained visual tree on a composition thread with '
              'a GPU. GUI.Forms describes once, keeps data, and generates on a CPU raster from that data.',
              'No GPU path by design: no device, shader or swap chain in any contract, so output is identical in a remote '
              'session, a virtual machine or a headless test.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('generation-kernels.svg', 'GUI.Forms Generation: gather, generate, kernels and the window raster')



# ---------------------------------------------------------------- one window: marks, regions, aggregation
REGION_CHANGES = [
    (1, RED, 'Hover on a button', ['Marked: a state mark (no layout, no style). Settle decides once from final state.',
                                   'Region: union of old and new picture extents, that button only.'],
     'Ran: one description, or none if this state was kept'),
    (2, RED, 'A caret blinks', ['Marked: invalidate(Rect), a localized mark.',
                                'Region: exactly that rectangle; its description collects nothing more. Checked builds verify nothing changed outside.'],
     'Ran: one description, paint of a few pixels'),
    (3, GRN, 'List scrolls by one row', ['Marked: a scroll copy. Pixels already shown are moved by copying.',
                                         'Region: only the band that scrolling exposed. Rows that moved are not described again.'],
     'Ran: copy, then paint of one band'),
    (4, ORG, 'A label grows', ['Marked: layout (measure, arrange) and paint. Layout runs for what depends on it.',
                               'Region: place it left and place it took. Siblings that did not move are untouched.'],
     'Ran: layout for dirty subtree, one description'),
    (5, MAG, 'A live surface publishes', ['Marked: nothing in this window\'s tree.',
                                          'Region: rows its damage covers, copied in. Overlay above: damaged where change lies '
                                          'beneath it, repainted over new frame, same tick.'],
     'Ran: row copy, paint of overlay share; no description'),
    (6, MUTED, 'A write of an equal value', ['Progress written as 42% again: no mark at all.',
                                             'Had it marked paint with nothing visible changed: new picture equals old one, region is '
                                             'empty, nothing is painted, revision counts as presented.'],
     'Ran: nothing'),
]


def _num(s, x, y, n, col):
    s.circle(x, y, 11, col)
    s.text(x, y + 5, str(n), SZ, WHITE, 'middle', True)


def _hl(s, x, y, w, h, col, dash=None, sw=2.2):
    d = f' stroke-dasharray="{dash}"' if dash else ''
    s.items.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="none" stroke="{col}" stroke-width="{sw}"{d}/>')


@figure
def window_regions():
    s = Svg()
    y = s.header('GUI.Forms: what one window repaints',
                 'One window, six changes, numbered; the next figure says for each what was marked, what region came of it, '
                 'and what ran. Outline styles are those of GUI.Forms invalidation overlay.')
    WX, WY, WW, WH = 45, y + 14, 590, 500
    s.rect(WX, WY, WW, WH, '#fbfcfd', INK, 8, 1.6, check=False)
    s.rect(WX, WY, WW, 28, '#e7ebef', INK, 8, 1.6, check=False)
    s.rect(WX + 1, WY + 18, WW - 2, 12, '#e7ebef', '#e7ebef', 0, 0, check=False)
    s.text(WX + WW / 2, WY + 20, 'a GUI.Forms window', SZ, MUTED, 'middle')
    for k in range(3):
        s.circle(WX + 16 + k * 16, WY + 14, 5, '#c9d1d9')
    for k, name in enumerate(['New', 'Open', 'Save', 'Find', 'Run']):
        x = WX + 16 + k * 78 + (30 if k > 2 else 0)
        s.rect(x, WY + 40, 70, 28, '#eef1f4' if k != 2 else '#dbe9ff', LINE, 5, 1.0, check=False)
        s.text(x + 35, WY + 59, name, SZ, INK, 'middle')
    _hl(s, WX + 16 + 2 * 78 - 2, WY + 38, 74, 32, RED)
    _num(s, WX + 16 + 2 * 78 + 89, WY + 54, 1, RED)
    LX, LY, LW, LH_ = WX + 16, WY + 84, 160, 400
    s.rect(LX, LY, LW, LH_, WHITE, LINE, 4, 1.0, check=False)
    for r in range(15):
        if r < 14:
            s.text(LX + 10, LY + 18 + r * 26, f'row {r + 7}', SZ, INK)
        if r:
            s.poly([(LX, LY + r * 26), (LX + LW, LY + r * 26)], '#e7ebef', 0.8, None, False, False)
    s.items.append(f'<rect x="{LX + 2}" y="{LY + 2}" width="{LW - 4}" height="{14 * 26 - 4}" fill="none" stroke="{GRN}" stroke-width="2" stroke-dasharray="12 5"/>')
    s.items.append(f'<rect x="{LX + 2}" y="{LY + 14 * 26}" width="{LW - 4}" height="{LH_ - 14 * 26 - 2}" fill="#e6f4ea" stroke="{GRN}" stroke-width="2"/>')
    s.text(LX + 10, LY + 18 + 14 * 26, 'row 21', SZ, GRN)
    s.poly([(LX + LW - 16, LY + 120), (LX + LW - 16, LY + 70)], GRN, 1.8, check=False)
    _num(s, LX + LW - 18, LY + 14 * 26 + 18, 3, GRN)
    RX = WX + 192
    s.rect(RX, WY + 86, 150, 22, '#fff4e5', ORG, 0, 1.6, '5 3', check=False)
    s.text(RX + 6, WY + 102, 'Status: ready', SZ, MUTED)
    s.rect(RX, WY + 114, 236, 22, '#fff4e5', ORG, 0, 1.6, '5 3', check=False)
    s.text(RX + 6, WY + 130, 'Status: indexing 1,204 files', SZ, INK)
    _num(s, RX + 254, WY + 125, 4, ORG)
    s.rect(RX, WY + 150, 380, 30, WHITE, LINE, 4, 1.0, check=False)
    s.text(RX + 8, WY + 170, 'typed text', SZ, INK)
    s.rect(RX + 92, WY + 155, 3, 20, INK, INK, 0, 0, check=False)
    _hl(s, RX + 88, WY + 153, 11, 24, RED)
    _num(s, RX + 118, WY + 165, 2, RED)
    s.rect(RX, WY + 196, 380, 220, '#0d2a4a', INK, 4, 1.0, check=False)
    s.text(RX + 12, WY + 218, 'live surface', SZ, '#9fc2ee')
    s.rect(RX + 2, WY + 300, 376, 46, '#17406e', '#17406e', 0, 0, check=False)
    s.items.append(f'<rect x="{RX + 2}" y="{WY + 300}" width="376" height="46" fill="none" stroke="{MAG}" stroke-width="3"/>')
    s.items.append(f'<rect x="{RX + 6}" y="{WY + 304}" width="368" height="38" fill="none" stroke="{MAG}" stroke-width="1"/>')
    s.rect(RX + 270, WY + 270, 94, 30, '#f6f8fa', INK, 6, 1.2, check=False)
    s.text(RX + 317, WY + 290, 'overlay', SZ, INK, 'middle')
    _hl(s, RX + 270, WY + 300, 94, 14, RED, None, 1.8)
    _num(s, RX + 30, WY + 323, 5, MAG)
    s.rect(RX, WY + 434, 130, 26, WHITE, LINE, 4, 1.0, check=False)
    s.text(RX + 10, WY + 452, 'Progress: 42%', SZ, INK)
    s.items.append(f'<rect x="{RX - 2}" y="{WY + 432}" width="134" height="30" fill="none" stroke="{LINE}" stroke-width="1.4" stroke-dasharray="2 3"/>')
    _num(s, RX + 150, WY + 447, 6, MUTED)
    y = WY + WH + 30
    half = (R - L) / 2
    for i, (n, col, title, _, _) in enumerate(REGION_CHANGES):
        cx = L + (i // 3) * half
        cy = y + (i % 3) * 28
        _num(s, cx + 11, cy - 5, n, col)
        s.text(cx + 30, cy, title, SZ, INK)
    s.h = y + 2 * 28 + 18
    s.out('window-regions.svg', 'One GUI.Forms window with six changes, each outlined as the invalidation overlay shows it')


@figure
def window_regions_changes():
    s = Svg()
    y = s.header('GUI.Forms: each change, what it marked and repainted',
                 'The six changes in the window above: what was marked, what region came of it, and what ran.') + 10
    for n, col, title, lines, ran in REGION_CHANGES:
        at = len(s.items)
        top = y
        _num(s, L + 22, y + 22, n, col)
        s.text(L + 42, y + 27, title, SZ, col if col != MUTED else INK, bold=True)
        b = y + 27 + LH + 2
        for t in lines:
            b = s.para(L + 16, b, t, R - L - 32, SZ, INK)
        b = s.para(L + 16, b + 2, ran, R - L - 32, SZ, MUTED, True)
        s.rect(L, top, R - L, b - top - 6, WHITE, col, 7, 1.8, at=at)
        y = b + 6
    s.h = y - 4
    s.out('window-regions-changes.svg', 'For each of six changes in one window: what was marked, the region, and what ran')


@figure
def window_regions_aggregation():
    s = Svg()
    y = s.header('GUI.Forms: from rectangles to one host frame')
    y = s.begin_band(y + 8, 'AGGREGATION')
    cw = (R - L - 24 - 16) / 2

    def m1(x, y):
        s.rect(x, y, 60, 40, WHITE, RED, 0, 1.8, check=False); s.rect(x + 60, y, 50, 40, WHITE, RED, 0, 1.8, check=False)
        s.poly([(x + 116, y + 20), (x + 144, y + 20)], INK, 1.6, check=False); s.rect(x + 152, y, 110, 40, WHITE, RED, 0, 2.4, check=False)
        s.rect(x, y + 50, 60, 30, WHITE, RED, 0, 1.8, check=False); s.rect(x + 40, y + 62, 60, 26, WHITE, RED, 0, 1.8, check=False)
        s.poly([(x + 116, y + 72), (x + 144, y + 72)], INK, 1.6, check=False); s.rect(x + 152, y + 50, 60, 30, WHITE, RED, 0, 1.8, check=False)
        s.rect(x + 192, y + 62, 60, 26, WHITE, RED, 0, 1.8, check=False)
        return y + 90

    def m2(x, y):
        import random
        random.seed(4)
        for k in range(22):
            s.rect(x + random.randint(0, 96), y + random.randint(0, 66), 12, 9, WHITE, RED, 0, 1.2, check=False)
        s.poly([(x + 116, y + 40), (x + 144, y + 40)], INK, 1.6, check=False); s.rect(x + 152, y, 110, 78, WHITE, RED, 0, 2.4, check=False)
        return y + 90

    def m3(x, y):
        for k, (nm, col) in enumerate([('overlay plane', BLU), ('control plane', RED), ('backplane', MUTED)]):
            s.rect(x, y + k * 30, 262, 26, WHITE, col, 0, 1.6)
            s.text(x + 10, y + k * 30 + 18, nm, SZ, col)
        return y + 90

    def m4(x, y):
        s.rect(x, y, 262, 86, WHITE, INK, 0, 1.2, check=False)
        s.rect(x + 12, y + 10, 60, 22, WHITE, RED, 0, 1.8, check=False); s.rect(x + 100, y + 44, 140, 30, WHITE, MAG, 0, 2.4, check=False)
        s.items.append(f'<rect x="{x + 14}" y="{y + 44}" width="70" height="30" fill="none" stroke="{GRN}" stroke-width="2" stroke-dasharray="12 5"/>')
        return y + 90

    minis = [('Merge rule', m1, 'Two rectangles join only when their union is an exact rectangle. Overlap alone keeps both.'),
             ('Capacity', m2, 'At most 64 rectangles per region. Past that, one bounding box: damage in spans, not specks.'),
             ('One region per paint plane', m3, 'backplane, control, overlay: each plane keeps its own damage; taken together for a frame.'),
             ('One host frame', m4, 'Screen region: damage, live regions, scroll clips. Each rectangle painted under its own clip.')]
    row_y = y
    bottoms = []
    for i, (title, draw, text) in enumerate(minis):
        x = L + 12 + (i % 2) * (cw + 16)
        if i == 2:
            row_y = max(bottoms) + 18
        s.text(x, row_y + 10, title, SZ, INK, bold=True)
        b = draw(x, row_y + 24)
        bottoms.append(s.para(x, b + 16, text, cw))
    bb = s.end_band(max(bottoms) - 4)
    y = bb + 26
    for t in ['Region is known before drawing: it comes from marks and from comparing each old picture with its new one, '
              'never from scanning pixels after a paint.',
              'Rectangles are grown outward to whole device pixels, and by reach of content effects above a control. At paint, '
              'rectangles that overlap or lie within two logical units are merged.',
              'Windows Forms: Invalidate adds a rectangle to an HWND update region; Windows hands OnPaint its bounding rectangle '
              'or region; a control repaints whatever it chooses inside it.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('window-regions-aggregation.svg', 'How GUI.Forms aggregates damage rectangles into one host frame')



# ---------------------------------------------------------------- STXlib I/O buffering
CLA, PUB, LEN_ = '#cfe0ff', '#ffe2a8', '#e3d4f7'
STX_SUB = ('One stream over a pipe or socket. Any thread produces or consumes; one waiter thread touches the handle. '
           'Nobody waits on anybody: refusal is a state.')


def _numbered(s, y, steps, col, name_w=150):
    """Numbered steps: a code name, then what it does, wrapped beside it."""
    for k, (a, b) in enumerate(steps):
        _num(s, L + 23, y - 5, k + 1, col)
        s.text(L + 42, y, a, SZ, INK, bold=True, mono=True)
        y = s.para(L + 42 + name_w, y, b, R - L - 54 - name_w) + 6
    return y


@figure
def stxlib_io_buffering():
    s = Svg()
    y = s.header('STXlib I/O buffering: send lanes', STX_SUB)
    y = s.begin_band(y + 8, 'SEND: LANES', '1 to 16 lanes per stream, each lane_bytes long, in one slab; order by ticket')
    y = _legend(s, y + 8, [('free: bit set in gate', WHITE), ('claimed: a producer encodes in place', CLA),
                           ('published: waiter\'s, to write', PUB), ('lent: Windows, in a pending write', LEN_)], L + 12, R - 12)
    y = s.para(L + 12, y + 18, 'gate word (64 bits, one compare-exchange decides all of it)', R - L - 24, SZ, INK, True) - 8
    fields = ['accepting', 'discard', 'sends', 'taken', 'generation (32 bits)', 'free lanes (16 bits)']
    ws = [tw(f) + 16 for f in fields]
    extra = (R - L - 24 - sum(ws)) / len(ws)
    gx = L + 12
    for f, w in zip(fields, ws):
        s.rect(gx, y, w + extra, 30, WHITE, INK, 0, 1.2)
        s.text(gx + (w + extra) / 2, y + 20, f, SZ, INK, 'middle')
        gx += w + extra
    y = s.para(L + 12, y + 30 + 30, 'lanes', R - L, SZ, INK, True) - 8
    states = [PUB, PUB, CLA, CLA, WHITE, PUB, WHITE, WHITE, CLA, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE]
    tick = ['t7', 't7', 't9', 't9', '', 't8', '', '', 't10', '', '', '', '', '', '', '']
    sw_ = (R - L - 24 - 15 * 2.4) / 16
    for k in range(16):
        x = L + 12 + k * (sw_ + 2.4)
        s.rect(x, y, sw_, 46, states[k], LINE, 3, 1.0)
        s.text(x + sw_ / 2, y + 18, str(k), SZ, MUTED, 'middle')
        if tick[k]:
            s.text(x + sw_ / 2, y + 38, tick[k], SZ, INK, 'middle', True)
    y = s.para(L + 12, y + 46 + 30, 'ticket ring (16 slots): entry = ticket and its lanes; waiter walks from send_next',
               R - L - 24, SZ, INK, True) - 8
    for k in range(16):
        x = L + 12 + k * (sw_ + 2.4)
        lab = {7: 't7', 8: 't8'}.get(k, '')
        s.rect(x, y, sw_, 30, '#fff8e6' if lab else WHITE, LINE, 3, 1.0)
        if lab:
            s.text(x + sw_ / 2, y + 20, lab, SZ, INK, 'middle', True)
    x7 = L + 12 + 7 * (sw_ + 2.4) + sw_ / 2
    s.poly([(x7, y + 52), (x7, y + 32)], MUTED, 1.4)
    s.text(x7 + 8, y + 52, 'send_next', SZ, MUTED, mono=True)
    y = s.para(L + 12, y + 80, 'Ring entries: t7 holds lanes 0 and 1, t8 holds lane 5. t7 and t8 are gathered now; t9 is claimed, '
               'not yet published, so t10 waits behind it.', R - L - 24)
    sb = s.end_band(y - 6)
    y = sb + 30
    y = _numbered(s, y, [('claim(bytes)', 'any thread: load gate, take k lowest free bits, one compare-exchange'),
                         ('ticket', 'one fetch_add: order of messages'),
                         ('encode in place', 'producer writes into its lanes; never waits here'),
                         ('publish(written)', 'unused lanes back at once; ring entry stored; backlog bit; wake'),
                         ('gather', 'waiter: tickets in order, up to 16 segments, one writev or WSASend'),
                         ('retire', 'waiter: one fetch_or returns freed lanes; if starved, raise writable')], ACC)
    y += 8
    y = s.para(L, y, 'would_block: fewer than k lanes free. Claim marks stream starved, loads gate again, then answers; waiter '
               'checks starved after freeing. A refusal never loses its wake.', R - L, SZ, INK) + 6
    for t in ['A ticket holds at least one lane until retired, so at most 16 are outstanding and ticket mod 16 names one.',
              'Head-of-line delay is bounded by a producer\'s encode time, never by a peer. Generation and accepting sit in that '
              'same gate word, so a claim can never land in a closed or reused stream.',
              'Lane contents in figure are an example state, not a capture.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('stxlib-io-buffering.svg', 'STXlib I/O buffering: send lanes, the gate word and the ticket ring')


@figure
def stxlib_io_receive():
    s = Svg()
    y = s.header('STXlib I/O buffering: a receive window', STX_SUB)
    y = s.begin_band(y + 8, 'RECEIVE: A WINDOW OVER SLACK', 'two integers and a buffer; offsets are 64-bit stream byte counts')
    bx, bw = L + 12, R - L - 24
    k = bw / 800
    by = y + 14
    s.rect(bx, by, bw, 40, WHITE, INK, 2, 1.2, check=False)
    for a, b, col, lab in [(120, 380, LEN_, 'granted, not yet retired'), (380, 530, PUB, 'delivered next'),
                           (530, 620, CLA, 'unframed'), (620, 800, None, 'room for reads')]:
        if col:
            s.rect(bx + a * k, by, (b - a) * k, 40, col, LINE, 0, 0.8, check=False)
        s.text(bx + (a + b) / 2 * k, by + 25, lab, SZ, INK if col else MUTED, 'middle')
    for x, lab in [(0, 'base'), (120, 'head'), (530, 'scan'), (620, 'tail'), (800, 'end')]:
        xx = bx + x * k
        s.poly([(xx, by - 6), (xx, by + 46)], INK, 1.2, None, False, False)
        anchor = 'start' if x == 0 else ('end' if x == 800 else 'middle')
        s.text(xx, by + 64, lab, SZ, INK, anchor, True, True)
    y = by + 96
    y = s.para(bx, y, 'head: consumer\'s. tail: waiter\'s (it reads into tail..end). scan: first byte a framer has not looked at, '
               'so each byte is looked at once.', bw) + 6
    y = s.para(bx, y, 'Delivery in_place: view valid until handler returns. Delivery granted: view valid until retire(grant), '
               'exactly once, in order, from any thread.', bw) + 6
    y = s.para(bx, y, 'Compaction only when no grant is live: a consumer\'s view never moves. Slack exceeds message_limit: a '
               'message is always contiguous.', bw) + 6
    y = s.para(bx, y, 'Full window, or consumer answers Take::would_block: no read is issued, kernel buffer fills, peer slows. '
               'Resumes when a quarter of window is free, or on resume().', bw, SZ, INK)
    rb = s.end_band(y - 6)
    y = _numbered(s, rb + 30, [('read', 'waiter: into tail..end, at most one window per pass'),
                               ('frame', 'newline, bytes, or length_prefixed; over message_limit ends stream'),
                               ('deliver', 'message(view) or message(view, grant)'),
                               ('retire(grant)', 'consumer, any thread: stores grant end; waiter moves head')], GRN, 130)
    s.h = y - 6
    s.out('stxlib-io-receive.svg', 'STXlib I/O buffering: a receive window over slack, its offsets and steps')


@figure
def stxlib_io_and_inventory():
    s = Svg()
    y = s.header('STXlib send lanes and GUI.Forms inventory',
                 'Same design as GUI.Forms inventory (live-surface buffers), which was derived from this one.')
    rows = [('ownership states', 'free, claimed, published, lent', 'free, writing, granted, presenting'),
            ('who holds', 'producer until publish; waiter until retire', 'producer until publish; window from tick until retire'),
            ('refusal as a state', 'claim answers would_block', 'try_acquire_write returns an empty lease'),
            ('free set', 'bits in gate word, lowest-first', 'bitmask, count-trailing-zeros'),
            ('order', 'ticket from one fetch_add', 'generation per buffer'),
            ('wake', 'a lane freeing raises writable', 'a buffer freeing calls presented wake'),
            ('bounded by', 'lanes, not latency', 'buffers, not display rate')]
    c0, c1, c2 = L + 10, L + 160, L + 160 + 245
    w0, w1, w2 = 140, 230, R - c2 - 10
    y += 14
    s.text(c1, y + 18, 'STXlib send lanes', SZ, INK, bold=True)
    s.text(c2, y + 18, 'GUI.Forms live-surface buffers', SZ, INK, bold=True)
    y += 30
    s.poly([(L, y), (R, y)], LINE, 1.2, None, False, False)
    for r, (a, b, c) in enumerate(rows):
        la, lb_, lc = wrap(a, w0, SZ, True), wrap(b, w1), wrap(c, w2)
        h = max(len(la), len(lb_), len(lc)) * LH + 14
        if r % 2 == 0:
            s.rect(L, y, R - L, h, BAND, BAND, 0, 0)
        s.lines(c0, y + 21, la, SZ, MUTED, bold=True)
        s.lines(c1, y + 21, lb_, SZ, INK)
        s.lines(c2, y + 21, lc, SZ, INK)
        y += h
    s.h = y + 16
    s.out('stxlib-io-and-inventory.svg', 'STXlib send lanes beside GUI.Forms live-surface buffers, point by point')


# ---------------------------------------------------------------- decision paths
DP_FACTS = ['mark has style: what its parts are made of changed', 'mark has measure or arrange', 'mark has paint',
            'state mark only: hover, focus, focus cue, enablement', 'its type follows GUI.Forms states',
            'these states were described before (remembered)', 'current specification was written under these states',
            'control is shown: not hidden, in view', 'committed size changed at arrange', 'localized mark: invalidate(Rect)',
            'an engine input or a transition step changed', 'new picture draws same as old one']
DP_OUTS = [('resolve', 'kept resolutions cleared; style place made current', AMB), ('layout', 'measure and arrange what is dirty', ACC),
           ('describe', 'paint routine runs once; picture kept', ACC), ('present only', 'picture recorded again; no routine', GRN),
           ('deferred', 'debt kept until shown', MUTED), ('region: that rectangle', 'nothing more is collected', RED),
           ('region: old and new extents', 'grown by effect reach', RED), ('nothing', 'no routine, no region, no paint', INK)]
DP_RULES = [([0], [], 0), ([1], [], 1), ([2, 7], [], 2), ([2], [7], 4), ([8, 7], [], 2),
            ([3, 4, 6], [], 7), ([3, 4, 5], [6], 3), ([3, 4], [5], 2), ([3], [4], 2),
            ([10, 7], [], 3), ([9], [], 5), ([11], [], 7), ([], [11], 6)]
DP_LEGEND = 'Each dot is one rule. Every fact joined to it by a solid line must hold; by a dashed line, must not hold.'


def _decision(name, title, sub, facts, outs, rules, notes, alt,
              fact_labels=DP_FACTS, outcomes=DP_OUTS, fact_gap=12):
    s = Svg()
    y = s.header(title, sub) + 14
    FX, FW, OX = L, 250, R - 210
    fbox = {}
    fy = y
    for i in facts:
        ls = wrap(fact_labels[i], FW - 24)
        h = len(ls) * LH + 14
        s.rect(FX, fy, FW, h, WHITE, LINE, 6, 1.2)
        s.lines(FX + 12, fy + 21, ls, SZ, INK)
        fbox[i] = Box(FX, fy, FW, h)
        fy += h + fact_gap
    fy -= fact_gap - 12
    obox = {}
    oy = y
    gap = max(12, ((fy - y) - sum((len(wrap(outcomes[o][1], 186)) + len(wrap(outcomes[o][0], 186, SZ, True))) * LH + 18 for o in outs)) / max(1, len(outs) - 1))
    for o in outs:
        nm, sub_, col = outcomes[o]
        ls = wrap(sub_, 186)
        nl = wrap(nm, 186, SZ, True)
        h = (len(ls) + len(nl)) * LH + 18
        c = col if col != MUTED else LINE
        s.rect(OX, oy, R - OX, h, WHITE, c, 7, 2.0)
        b = s.lines(OX + 12, oy + 22, nl, SZ, col if col != MUTED else INK, bold=True)
        s.lines(OX + 12, b, ls, SZ, MUTED)
        obox[o] = Box(OX, oy, R - OX, h)
        oy += h + gap
    jx0, jx1 = FX + FW + 40, OX - 40

    def curve(x1, y1, x2, y2, col, dash=False):
        d = ' stroke-dasharray="6 4"' if dash else ''
        mx = (x1 + x2) / 2
        s.items.append(f'<path d="M{x1:.0f},{y1:.0f} C{mx:.0f},{y1:.0f} {mx:.0f},{y2:.0f} {x2:.0f},{y2:.0f}" fill="none" '
                       f'stroke="{col}" stroke-width="1.6" opacity="0.9"{d}/>')
    for k, (yes, no, o) in enumerate(rules):
        col = outcomes[o][2]
        ys = [fbox[i].cy for i in yes + no]
        jy = sum(ys) / len(ys) * 0.55 + obox[o].cy * 0.45
        jx = jx0 + (jx1 - jx0) * (k + 0.5) / len(rules)
        for i in yes:
            curve(FX + FW, fbox[i].cy, jx, jy, col)
        for i in no:
            curve(FX + FW, fbox[i].cy, jx, jy, col, True)
        curve(jx, jy, OX, obox[o].cy, col)
        s.circle(jx, jy, 6, col)
    y = max(fy, oy) + 16
    for t in notes:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out(name, alt)


@figure
def decision_paths():
    _decision('decision-paths.svg', 'What decides: style, layout and paint marks',
              DP_LEGEND + ' Facts are bits and comparisons read at settle and at describe. None is decided at a write.',
              [0, 1, 2, 7, 8], [0, 1, 2, 4], DP_RULES[0:5],
              ['Reading it: a paint mark on a shown control describes it; on a hidden one its debt waits.'],
              'What decides that a control resolves, lays out, describes, or defers')


@figure
def decision_paths_state_marks():
    _decision('decision-paths-state-marks.svg', 'What decides: state marks', DP_LEGEND,
              [3, 4, 5, 6], [7, 3, 2], DP_RULES[5:9],
              ['Reading it: a state mark on a type that follows GUI.Forms states costs nothing if nothing changed since its '
               'specification was written, a re-recording if those states were seen before, one description otherwise.'],
              'What decides that a state mark presents again, describes, or does nothing')


@figure
def decision_paths_regions():
    _decision('decision-paths-regions.svg', 'What decides: presents and regions', DP_LEGEND,
              [10, 7, 9, 11], [3, 5, 6, 7], DP_RULES[9:13],
              ['Reading it: whatever ran, an equal picture collects no region and paints nothing.',
               'Windows Forms has two inputs to this decision and both are imperative: Invalidate (a rectangle) and a layout '
               'request. What changed, and whether anything visible changed, is not known to it.'],
              'What decides that a control presents only, what region it collects, or that nothing is painted')



# ---------------------------------------------------------------- control flow, cut by lane
PC = {'α': ('#9a6700', '#fff8e6'), 'β': ('#8250df', '#f6f0ff'), 'γ': ('#1a7f37', '#eafaee'), 'δ': ('#bf3989', '#ffeff7'),
      'ε': ('#cf222e', '#ffeeee'), 'ζ': ('#1b7c83', '#e8f8f9'), 'η': ('#bc4c00', '#fff1e5')}
CF_LEGEND = ('A box is a process. A blue node is a wire: a named thing one process hands another. A wire that leaves its lane is '
             'cut into a pair of ports with one name; a dashed line joins a pair. Left to right inside a lane.')


def cf_h(kind, w, name, sub=(), mono=None):
    mono = (kind == 'proc') if mono is None else mono
    inner = w - (30 if kind == 'port' else 16)
    nl = wrap(name, inner, SZ, True, mono)
    sl = [x for t in sub for x in wrap(t, inner)]
    return (len(nl) + len(sl)) * LH + 12


def cf_el(s, kind, x, y, w, name, sub=(), key=None, tag=None, h=None, mono=None):
    """One element of the control flow: proc, wire, ext (the OS) or port."""
    mono = (kind == 'proc') if mono is None else mono
    label = f'{key}  {name}' if key else name
    h = max(h or 0, cf_h(kind, w, label, sub, mono))
    inner = w - (30 if kind == 'port' else 16)
    nl = wrap(label, inner, SZ, True, mono)
    sl = [t_ for t in sub for t_ in wrap(t, inner)]
    if kind == 'proc':
        s.rect(x, y, w, h, WHITE, INK, 3, 1.5)
        col = INK
    elif kind == 'wire':
        s.rect(x, y, w, h, '#eef4ff', ACC, 5, 1.4)
        col = '#0a3069'
    elif kind == 'ext':
        s.rect(x, y, w, h, BAND, MUTED, 5, 1.4, '5 3')
        col = INK
    else:
        col, tint = PC[key]
        pts = f'{x},{y} {x + w - 14},{y} {x + w},{y + h / 2} {x + w - 14},{y + h} {x},{y + h}'
        s.items.append(f'<polygon points="{pts}" fill="{tint}" stroke="{col}" stroke-width="1.7" stroke-linejoin="round"/>')
        s.segs += [((x, y), (x + w - 14, y)), ((x, y + h), (x + w - 14, y + h)), ((x, y), (x, y + h))]
    cx = x + (w - 14) / 2 if kind == 'port' else x + w / 2
    top = y + (h - (len(nl) + len(sl)) * LH) / 2
    for i, t in enumerate(nl):
        s.text(cx, top + i * LH + LH / 2 + 5, t, SZ, col, 'middle', True, mono)
    top += len(nl) * LH
    for i, t in enumerate(sl):
        s.text(cx, top + i * LH + LH / 2 + 5, t, SZ, MUTED, 'middle')
    if tag:
        s.text(x + w / 2, y - 7, tag, SZ, MUTED, 'middle')
    return Box(x, y, w, h)


def cf_conn(s, a, b, col=INK):
    (x1, y1), (x2, y2) = a, b
    mx = (x1 + x2) / 2
    s.items.append(f'<path d="M{x1:.1f},{y1:.1f} C{mx:.1f},{y1:.1f} {mx:.1f},{y2:.1f} {x2:.1f},{y2:.1f}" fill="none" stroke="{col}" stroke-width="1.4"/>')
    for x, y in (a, b):
        s.circle(x, y, 3, col)


def cf_path(s, pts, col=INK, dash=None, sw=1.4, dots=True, r=8):
    d = f'M{pts[0][0]:.1f},{pts[0][1]:.1f}'
    for i in range(1, len(pts) - 1):
        (x0, y0), (x1, y1), (x2, y2) = pts[i - 1], pts[i], pts[i + 1]

        def toward(ax, ay, bx, by):
            n = max(1e-6, ((bx - ax) ** 2 + (by - ay) ** 2) ** 0.5)
            k = min(r, n / 2) / n
            return ax + (bx - ax) * k, ay + (by - ay) * k
        ax, ay = toward(x1, y1, x0, y0)
        bx, by = toward(x1, y1, x2, y2)
        d += f' L{ax:.1f},{ay:.1f} Q{x1:.1f},{y1:.1f} {bx:.1f},{by:.1f}'
    d += f' L{pts[-1][0]:.1f},{pts[-1][1]:.1f}'
    da = f' stroke-dasharray="{dash}"' if dash else ''
    s.items.append(f'<path d="{d}" fill="none" stroke="{col}" stroke-width="{sw}"{da}/>')
    s.segs += list(zip(pts, pts[1:]))
    if dots:
        for x, y in (pts[0], pts[-1]):
            s.circle(x, y, 3, col)


def cf_cut(s, key, pts):
    cf_path(s, pts, PC[key][0], '5 4', 1.7, False)


def cf_lane(s, y, title, desc):
    """Lane title and description; returns (index for the frame, first free y)."""
    at = len(s.items)
    s.text(L + 12, y + 24, title, 16, INK, bold=True)
    b = s.para(L + 12, y + 24 + 22, desc, 400)
    return at, b + 4


def cf_lane_end(s, at, top, bottom):
    s.rect(L, top, R - L, bottom - top, '#fbfcfe', ACC, 8, 1.3, '3 4', check=False, at=at)
    return bottom


L_ = lambda b, dy=0: (b.x, b.cy + dy)
R_ = lambda b, dy=0: (b.r, b.cy + dy)


@figure
def control_flow():
    s = Svg()
    y = s.header('GUI.Forms control flow, lane 1: per entry', CF_LEGEND)
    top = y + 8
    at, y = cf_lane(s, top, 'Per entry', 'Interaction, with Evaluation and Acquisition on demand. UI thread. No frame is involved: '
                    'a burst of input goes round many times before anything is drawn.')
    ya = y + 26
    ha = max(cf_h('ext', 118, 'native entry', ['input, posted work, timer, display tick']),
             cf_h('proc', 92, 'dispatch', ['one at a time, to completion']), cf_h('wire', 76, 'write', ['value changes now']),
             cf_h('proc', 100, 'mark_dirty', ['a typed mark only: no layout, no paint']),
             cf_h('port', 170, 'α  PendingTouch', ['marks, merged by OR per Segment']))
    ext = cf_el(s, 'ext', L + 12, ya, 118, 'native entry', ['input, posted work, timer, display tick'], h=ha)
    disp = cf_el(s, 'proc', L + 150, ya, 92, 'dispatch', ['one at a time, to completion'], tag='Interaction', h=ha)
    wr = cf_el(s, 'wire', L + 262, ya, 76, 'write', ['value changes now'], h=ha)
    mk = cf_el(s, 'proc', L + 358, ya, 100, 'mark_dirty', ['a typed mark only: no layout, no paint'], tag='Interaction', h=ha)
    pa = cf_el(s, 'port', R - 12 - 170, ya, 170, 'PendingTouch', ['marks, merged by OR per Segment'], key='α', h=ha)
    cf_conn(s, R_(ext), L_(disp, -10)); cf_conn(s, R_(disp, -10), L_(wr)); cf_conn(s, R_(wr), L_(mk)); cf_conn(s, R_(mk), L_(pa))
    yb = ya + ha + 26
    q = cf_el(s, 'wire', L + 262, yb + 30, 90, 'question')
    rb = cf_el(s, 'proc', L + 380, yb, 150, 'read barrier', ['Evaluation, for what is dirty'], mono=False)
    rv = cf_el(s, 'proc', L + 380, rb.b + 12, 150, 'resolver', ['Acquisition, for what it needs'], mono=False, h=rb.h)
    an1 = cf_el(s, 'wire', R - 12 - 88, rb.y, 88, 'arranged geometry', h=rb.h)
    an2 = cf_el(s, 'wire', R - 12 - 88, rv.y, 88, 'resolved state', h=rv.h)
    q = Box(q.x, q.y, q.w, q.h)
    cf_path(s, [(disp.r, disp.cy + 10), (disp.r + 10, disp.cy + 10), (disp.r + 10, q.cy), (q.x, q.cy)])
    cf_conn(s, R_(q), L_(rb)); cf_conn(s, R_(q), L_(rv)); cf_conn(s, R_(rb), L_(an1)); cf_conn(s, R_(rv), L_(an2))
    lb = rv.b + 22
    cf_path(s, [(an1.r, an1.cy), (R - 4, an1.cy), (R - 4, lb), (disp.x + 20, lb), (disp.x + 20, disp.b)])
    cf_path(s, [(an2.r, an2.cy), (R - 4, an2.cy)], dots=False)
    s.circle(an2.r, an2.cy, 3, INK)
    s.text(disp.x + 24, lb + 20, 'answers return to their handler: this loop runs inside one entry', SZ, MUTED)
    yc = lb + 66
    hc = cf_h('proc', 220, 'damage collection', ['collectDamage, collect_damage or service_windows; every entry ends here; '
                                                 'a frame begins nowhere else'], False)
    col = cf_el(s, 'proc', L + 190, yc, 220, 'damage collection', ['collectDamage, collect_damage or service_windows; every entry '
                                                                  'ends here; a frame begins nowhere else'], tag='Interaction', mono=False)
    gin = cf_el(s, 'port', L + 12, col.cy - 22, 140, 'region', key='γ', h=44)
    ox = R - 12 - 170
    rd = cf_el(s, 'ext', ox, yc - 14, 170, 'redraw rectangles', ['to OS, one per rectangle'])
    wk = cf_el(s, 'ext', ox, rd.b + 10, 170, 'wake', ['armed at next_wake()'])
    bo = cf_el(s, 'port', ox, wk.b + 10, 170, 'take_damage', ['opens a frame'], key='β')
    cf_conn(s, R_(gin), L_(col)); cf_conn(s, R_(col, -14), L_(rd)); cf_conn(s, R_(col), L_(wk)); cf_conn(s, R_(col, 14), L_(bo))
    ex = disp.x + 8
    cf_path(s, [(ex, disp.b), (ex, yc - 34), (col.x + 30, yc - 34), (col.x + 30, col.y)])
    s.text(ex - 8, yc - 40, 'entry ends', SZ, MUTED, 'end')
    bottom = cf_lane_end(s, at, top, max(bo.b, col.b) + 16)
    y = bottom + 28
    for t in ['Reading it: a write crosses to a frame only as marks (α). Production starts only when an entry ends in damage '
              'collection (β), and what comes back is a region (γ). Gray dashed nodes are OS: redraw rectangles leave this lane '
              'and return as a draw request (lane 3).',
              'Form after cut hypergraphs of string diagrams.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('control-flow.svg', 'GUI.Forms control flow, lane 1: per entry, from native entry to damage collection')


@figure
def control_flow_frame():
    s = Svg()
    y = s.header('GUI.Forms control flow, lane 2: frame preparation', CF_LEGEND)
    top = y + 8
    at, y = cf_lane(s, top, 'Frame preparation', 'Evaluation, Acquisition, Production. Window frame sequence, at take_damage '
                    'and again at draw. Bits drive every step: cost follows what changed, not tree size.')
    y1 = y + 30
    a2 = cf_el(s, 'port', L + 12, y1, 172, 'PendingTouch', key='α', h=40)
    b2 = cf_el(s, 'port', L + 12, a2.b + 12, 172, 'take_damage', key='β', h=40)
    st = cf_el(s, 'proc', L + 208, y1 + 10, 104, 'settle', ['marks become owed work'], tag='Evaluation')
    fb = cf_el(s, 'wire', L + 334, y1 + 4, 140, 'DescribeState', ['resolve, describe, present owed'])
    rs = cf_el(s, 'proc', R - 12 - 132, y1, 132, 'resolve', [], tag='Acquisition', h=40)
    ly = cf_el(s, 'proc', R - 12 - 132, rs.b + 30, 132, 'layout', ['measure, arrange'], tag='Evaluation')
    cf_conn(s, R_(a2), L_(st, -8)); cf_conn(s, R_(b2), L_(st, 8)); cf_conn(s, R_(st), L_(fb))
    cf_conn(s, R_(fb), L_(rs)); cf_conn(s, R_(fb), L_(ly))
    g1 = max(ly.b, b2.b, fb.b) + 24
    y2 = g1 + 34
    wrs = cf_el(s, 'wire', L + 12, y2, 136, 'resolved state', h=40)
    wge = cf_el(s, 'wire', L + 12, wrs.b + 12, 136, 'geometry', h=40)
    cf_path(s, [(rs.r, rs.cy), (R - 2, rs.cy), (R - 2, g1 + 6), (L + 2, g1 + 6), (L + 2, wrs.cy), (wrs.x, wrs.cy)])
    cf_path(s, [(ly.r, ly.cy), (R - 7, ly.cy), (R - 7, g1 + 14), (L + 7, g1 + 14), (L + 7, wge.cy), (wge.x, wge.cy)])
    ds = cf_el(s, 'proc', L + 174, y2 + 6, 120, 'describe', ['paint routine, once per owed'], tag='Production')
    sp = cf_el(s, 'wire', L + 318, y2 + 12, 140, 'specification', ['parts, covers, commands'])
    pr = cf_el(s, 'proc', R - 12 - 150, y2 + 12, 150, 'present', ['no routine runs'], tag='Production')
    cf_conn(s, R_(wrs), L_(ds, -8)); cf_conn(s, R_(wge), L_(ds, 8)); cf_conn(s, R_(ds), L_(sp)); cf_conn(s, R_(sp), L_(pr))
    g2 = max(wge.b, ds.b, sp.b, pr.b) + 24
    y3 = g2 + 34
    pc = cf_el(s, 'wire', L + 12, y3, 160, 'picture', ['paint list per control, plane'])
    pl = cf_el(s, 'proc', L + 230, pc.cy - 20, 90, 'plan', [], tag='Production', h=40)
    g2_ = cf_el(s, 'port', R - 12 - 220, y3 - 10, 220, 'region', ['old picture against new'], key='γ')
    d2 = cf_el(s, 'port', R - 12 - 220, g2_.b + 12, 220, 'window plan', key='δ', h=40)
    cf_path(s, [(pr.r, pr.cy), (R - 2, pr.cy), (R - 2, g2 + 8), (L + 2, g2 + 8), (L + 2, pc.cy), (pc.x, pc.cy)])
    cf_conn(s, R_(pc), L_(pl)); cf_conn(s, R_(pl, -8), L_(g2_)); cf_conn(s, R_(pl, 8), L_(d2))
    bottom = cf_lane_end(s, at, top, max(d2.b, pc.b) + 18)
    y = bottom + 28
    y = s.para(L, y, 'Reading it: marks (α) and the frame opened at take_damage (β) come from lane 1; the region (γ) goes back '
               'to lane 1, the window plan (δ) on to lane 3.') + 6
    s.h = y - 6
    s.out('control-flow-frame.svg', 'GUI.Forms control flow, lane 2: frame preparation, from marks to region and window plan')


@figure
def control_flow_output():
    s = Svg()
    y = s.header('GUI.Forms control flow, lanes 3 and 4: draw, emission', CF_LEGEND)
    # lane 3: draw
    top3 = y + 8
    at3, y = cf_lane(s, top3, 'Draw', 'Generation. No control code, no theme lookup, no layout.')
    y1 = y + 30
    d3 = cf_el(s, 'port', L + 12, y1, 150, 'window plan', key='δ', h=40)
    dr = cf_el(s, 'ext', L + 12, d3.b + 12, 150, 'draw request', ['OS, for rectangles damage collection asked for'])
    ga = cf_el(s, 'proc', L + 196, y1 + 14, 130, 'gather', ['plan items under rectangles; hidden ones skipped'], tag='Generation', mono=False)
    fbt = cf_el(s, 'wire', L + 350, y1 + 30, 110, 'frame batch', ['runs by level, kind'])
    gn = cf_el(s, 'proc', R - 12 - 160, y1 + 14, 160, 'generate', ['stx_skia kernels; levels on a thread pool'], tag='Generation', mono=False)
    cf_conn(s, R_(d3), L_(ga, -8)); cf_conn(s, R_(dr), L_(ga, 8)); cf_conn(s, R_(ga), L_(fbt)); cf_conn(s, R_(fbt), L_(gn))
    r2 = max(dr.b, ga.b, gn.b) + 22
    e3 = cf_el(s, 'port', R - 12 - 180, r2, 180, 'window raster', ['region drawn'], key='ε')
    cf_conn(s, (gn.cx, gn.b), (e3.cx - 7, e3.y))
    ny = s.para(L + 12, r2 + 14, 'Preparation runs again before gather: OS schedules draw, and marks can arrive between.', 400) + 4
    ny = s.para(L + 12, ny, 'Items of one level share no pixel, so a level is drawn by several threads without locks.', 400)
    b3 = cf_lane_end(s, at3, top3, max(e3.b, ny - 8) + 16)
    # lane 4: emission
    top4 = b3 + 30
    at4, y = cf_lane(s, top4, 'Emission', 'Managed by a host. GUI.Forms output goes out opaque.')
    y4 = y + 12
    e4 = cf_el(s, 'port', L + 330, y4, 180, 'window raster', key='ε', h=40)
    r4 = e4.b + 34
    z4 = cf_el(s, 'port', L + 12, r4 + 14, 120, 'frame', key='ζ', h=44)
    plf = cf_el(s, 'proc', L + 156, r4, 150, 'place live frames', ['copy damaged rows; repaint what is drawn above'], mono=False)
    hand = cf_el(s, 'proc', L + 330, r4 + 14, 110, 'hand to OS', [], mono=False, h=50)
    scr = cf_el(s, 'ext', R - 12 - 170, r4 - 10, 170, 'pixels on screen', [])
    rc = cf_el(s, 'ext', R - 12 - 170, scr.b + 12, 170, 'PaintReceipt', ['rendered revision becomes presented only by it'], mono=True)
    h4 = cf_el(s, 'port', plf.x, plf.b + 22, 170, 'presented', ['generation shown, display timing'], key='η')
    cf_conn(s, R_(z4), L_(plf)); cf_conn(s, R_(plf), L_(hand, 8))
    cf_path(s, [(plf.x + 20, plf.b), (plf.x + 20, h4.y)])
    cf_path(s, [(hand.x + 30, e4.b), (hand.x + 30, hand.y)])
    cf_conn(s, R_(hand, -8), L_(scr)); cf_conn(s, R_(hand, 8), L_(rc))
    s.text(hand.r - 4, hand.y - 8, 'Emission', SZ, MUTED, 'end')
    s.text(plf.cx, plf.y - 8, 'Emission', SZ, MUTED, 'middle')
    b4 = cf_lane_end(s, at4, top4, max(rc.b, h4.b) + 16)
    cf_cut(s, 'ε', [(e3.x + 30, e3.b), (e3.x + 30, top4 - 14), (e4.x + 120, top4 - 14), (e4.x + 120, e4.y)])
    y = b4 + 28
    y = s.para(L, y, 'Reading it: draw starts only when the OS asks, reads a plan (δ) and runs no control code. The frame (ζ) '
               'comes from a producer (lane 5); what was shown (η) goes back to it.') + 6
    s.h = y - 6
    s.out('control-flow-output.svg', 'GUI.Forms control flow, lanes 3 and 4: draw and emission, joined by the window raster')


@figure
def control_flow_producer():
    s = Svg()
    y = s.header('GUI.Forms control flow, lane 5: producer', CF_LEGEND)
    top5 = y + 8
    at5, y = cf_lane(s, top5, 'Producer', 'Its own thread and clock. A stalled UI thread never stops it.')
    y5 = y + 20
    h5 = cf_el(s, 'port', L + 12, y5, 130, 'presented', key='η', h=44)
    pcr = cf_el(s, 'proc', L + 166, y5 - 4, 170, 'LiveSurfacePacer', ['inventory or display pacing'])
    ms = cf_el(s, 'wire', L + 360, y5, 100, 'may start', h=44)
    aq = cf_el(s, 'proc', R - 12 - 170, y5 - 4, 170, 'try_acquire_write', ['never blocks'], h=pcr.h)
    cf_conn(s, R_(h5), L_(pcr)); cf_conn(s, R_(pcr), L_(ms)); cf_conn(s, R_(ms), L_(aq))
    g5 = max(pcr.b, aq.b) + 18
    y6 = g5 + 26
    ls = cf_el(s, 'wire', L + 12, y6, 120, 'write lease', h=44)
    pb = cf_el(s, 'proc', L + 160, y6 - 4, 170, 'publish(damage)', ['a whole frame'])
    z5 = cf_el(s, 'port', R - 12 - 130, y6, 130, 'frame', key='ζ', h=44)
    cf_path(s, [(aq.r, aq.cy), (R - 4, aq.cy), (R - 4, g5 + 4), (L + 4, g5 + 4), (L + 4, ls.cy), (ls.x, ls.cy)])
    cf_conn(s, R_(ls), L_(pb)); cf_conn(s, R_(pb), L_(z5))
    b5 = cf_lane_end(s, at5, top5, max(pb.b, z5.b) + 16)
    y = s.para(L, b5 + 28, 'Reading it: a producer meets a window at two ports only: a published frame (ζ) and a report of what '
               'was shown (η), both in lane 4.') + 6
    s.h = y - 6
    s.out('control-flow-producer.svg', 'GUI.Forms control flow, lane 5: a producer, from presented report to published frame')



# ---------------------------------------------------------------- who names whom (layer matrix)
LM_NOTES = [
    ('E7', [('theme', 'control'), ('theme', 'window')], 'theme names Control and Window',
     'Theme\'s public declarations take a control or a window (part painting, the canvas look, a window\'s backdrop). They '
     'are declared in theme and defined in control and resolver; callers call them there. The theme area itself reads no control.'),
    ('E1', [('control', 'surface_root')], 'control names SurfaceRoot and its access types',
     'A control tree and its root are mutual by design: a control reaches its root to mark, to take capture and focus. '
     'The list of names is frozen.'),
    ('E2', [('control', 'window'), ('surface_root', 'window')], 'control and surface_root name Window',
     'A control\'s window() and the root\'s link back to the window presenting it. It observes and never owns.'),
    ('E3', [('surface_root', 'controls'), ('window', 'controls')], 'surface_root and window name RuleSet',
     'A designed seam: core holds a window\'s rule set and never names its members.'),
]


def _lm_load():
    m = json.loads((OUT / 'layer_matrix.json').read_text(encoding='utf-8'))
    ids = {}
    for e in m['exceptions']:
        ids.setdefault((e['from'], e['to']), e['id'])
    return m, ids


def _lm_id(ids, src, dst):
    for key in ((src, dst), ('core/*', dst) if src.startswith('core/') else None, (src, 'core/*') if dst.startswith('core/') else None):
        if key and key in ids:
            return ids[key]
    return ''


@figure
def layer_matrix():
    m, ids = _lm_load()
    areas = m['areas']
    short = lambda a: a.split('/')[-1]
    s = Svg()
    y = s.header('Who names whom in GUI.Forms core',
                 'A row names its columns. Areas stand in the layer manifest\'s order, lowest first, so the rule is a lower '
                 'triangle: an area names only areas before it. A number is how many distinct names. Above the diagonal '
                 'nothing stands unless the manifest names it as an exception.')
    n = len(areas)
    lw = max(tw(f'{i + 1}  {short(a)}', SZ, True) for i, a in enumerate(areas)) + 14
    MX = L + lw
    CW = (R - MX) / n
    CH = 40
    MY = y + 40
    s.text(MX + n * CW / 2, MY - 30, 'is named', SZ, MUTED, 'middle')
    s.text(L, MY - 8, 'names', SZ, MUTED)
    for j, a in enumerate(areas):
        s.text(MX + j * CW + CW / 2, MY - 8, str(j + 1), SZ, INK if j < 9 else MUTED, 'middle', True)
        s.text(MX - 10, MY + j * CH + CH / 2 + 5, f'{j + 1}  {short(a)}', SZ, INK if j < 9 else MUTED, 'end', True)
    for i, src in enumerate(areas):
        for j, dst in enumerate(areas):
            x, yy = MX + j * CW, MY + i * CH
            c = m['cells'].get(f'{src} -> {dst}')
            if i == j:
                s.rect(x, yy, CW, CH, '#d0d7de', '#d0d7de', 0, 1, check=False)
                continue
            if j < i:
                k = c['names'] if c else 0
                shade = WHITE if not k else ['#eef4ff', '#dbe8ff', '#c2d8ff', '#a6c5ff'][min(3, len(str(k)) - 1 + (1 if k >= 30 else 0))]
                s.rect(x, yy, CW, CH, shade, '#d0d7de', 0, 1, check=False)
                if k:
                    s.text(x + CW / 2, yy + CH / 2 + 5, str(k), SZ, '#0a3069', 'middle')
                continue
            exempt = c.get('exempt', []) if c else []
            held = (len(c.get('upward_names', [])) + c.get('upward_includes', 0)) if c else 0
            if not c or not (exempt or held):
                s.rect(x, yy, CW, CH, '#fbfcfd', '#e6eaef', 0, 1, check=False)
                continue
            if not exempt:
                s.rect(x + 1.5, yy + 1.5, CW - 3, CH - 3, '#f6f8fa', '#8c959f', 3, 1.2, '4 3', check=False)
                s.text(x + CW / 2, yy + CH / 2 + 5, str(held), SZ, MUTED, 'middle')
                continue
            s.rect(x + 1.5, yy + 1.5, CW - 3, CH - 3, '#fff8e6', AMB, 3, 2, check=False)
            s.text(x + CW / 2, yy + 17, _lm_id(ids, src, dst), SZ, AMB, 'middle', True)
            label = str(len(exempt)) + (f' +{held}' if held else '')
            s.text(x + CW / 2, yy + 33, label, SZ, AMB, 'middle')
    s.items.append(f'<path d="M{MX},{MY} L{MX + n * CW:.1f},{MY + n * CH}" stroke="#8c959f" stroke-width="1" stroke-dasharray="4 4" fill="none"/>')
    y = MY + n * CH + 30
    y = _legend(s, y, [('allowed: names used from an earlier area', '#c2d8ff'),
                       ('named exception, number of types and any additional includes', '#fff8e6'),
                       ('recorded count above the diagonal: may fall, never rise', '#f6f8fa')]) + 12
    y = s.para(L, y, 'Rows 1 to 9 are core areas. Rows 10 and 11 show the controls and render libraries. Each exception\'s '
               'reason is in the next figure.') + 6
    s.h = y - 6
    s.out('layer-matrix.svg', 'Who names whom among GUI.Forms core areas: a lower triangle with named exceptions')


@figure
def layer_matrix_exceptions():
    s = Svg()
    y = s.header('Why each exception above the diagonal is needed', 'Exception text is the manifest\'s, shortened.') + 12
    for tag, cells, head, text in LM_NOTES:
        at = len(s.items)
        top = y
        s.rect(L + 12, y + 12, 44, 22, AMB, AMB, 4, 1, check=False)
        s.text(L + 34, y + 28, tag, SZ, WHITE, 'middle', True)
        b = s.para(L + 68, y + 28, head, R - L - 80, SZ, INK, True)
        b = s.para(L + 14, b + 4, 'cells: ' + ', '.join(f'{a} → {c}' for a, c in cells), R - L - 28, SZ, AMB)
        b = s.para(L + 14, b, text, R - L - 28)
        s.rect(L, top, R - L, b - top - 4, WHITE, AMB, 6, 1.6, at=at)
        y = b + 10
    s.h = y - 6
    s.out('layer-matrix-exceptions.svg', 'Each exception to the layer order, the cells it covers and why it is needed')


# ---------------------------------------------------------------- C window lifecycle
def _span(s, x, end, y, text, fill, h=28, col=INK, bold=False):
    """One interval in an inventory, with a shared coordinate system across rows."""
    s.rect(x, y, end - x, h, fill, LINE, 2, 1)
    if text:
        assert tw(text, bold=bold) + 6 <= end - x, text
        s.text((x + end) / 2, y + h / 2 + 5, text, SZ, col, 'middle', bold)


# The automatic dark theme inverts lightness. Use deeper inks for small
# annotations so they also stay legible on the raised dark panel.
class FlowSvg(Svg):
    ink = {MUTED: '#303944', ACC: '#00377a', PUR: '#411681', AMB: '#543300',
           RED: '#810d1b', GRN: '#074623', '#0a3069': '#042452'}

    def text(self, x, y, s, size=SZ, fill=INK, anchor='start', bold=False, mono=False):
        return super().text(x, y, s, size, self.ink.get(fill, fill), anchor, bold, mono)


@figure
def window_ownership():
    s = FlowSvg()
    s.header('GUI.Forms window lifecycle', 'Follow window B through a run. Blue boxes show what the handle reports before, during and after the run.')
    def route(points, col):
        cf_path(s, points[:-1] + [(points[-1][0], points[-1][1] - (5 if points[-2][1] < points[-1][1] else -5))], col, sw=1.6, dots=False)
        s.circle(*points[0], 3, col)
        x, y = points[-1]
        s.writes([(x,y - (12 if points[-2][1] < y else -12)), (x,y)], col)

    def lane(top, bottom, title):
        cf_lane_end(s, len(s.items), top, bottom)
        s.text(340, top + 29, title, bold=True, anchor='middle', size=16)

    def state(y, label, detail):
        return cf_el(s,'wire',34,y,146,label,[detail],h=68)

    def process(x, y, w, title, desc):
        return cf_el(s,'proc',x,y,w,title,[desc],mono=False,h=68)

    lane(98,332,'The handle owns the window')
    made = state(160, 'created', 'can start a run')
    start = process(207,160,117,'begin_run','reserve a run')
    prep = process(351,160,106,'prepare','size and theme')
    take = process(484,160,162,'take_for_run','move ownership')
    for a,b in ((made,start),(start,prep),(prep,take)):
        s.writes([R_(a),L_(b)],INK)
    for x,y,dest,label in [(start.cx,260,130,'A is running'),(prep.cx,304,82,'setup failed • release the reservation')]:
        route([(x,start.b),(x,y),(dest,y),(dest,made.b)],AMB)
        s.text((x+dest)/2,y-8,label,fill=AMB,anchor='middle')
    lane(376,606,'The application owns the window')
    running = state(439,'running','can request close')
    request = process(207,439,117,'closing','call the handler')
    closed = process(351,439,106,'closed','notify caller')
    clean = process(484,439,162,'end_run','clear the window reference')
    for a,b in ((running,request),(request,closed),(closed,clean)):
        s.writes([R_(a),L_(b)],INK)
    route([(take.cx,take.b),(take.cx,354),(running.cx,354),(running.cx,running.y)],ACC)
    s.text(358,347,'Application::run',fill=ACC,mono=True,anchor='middle')
    route([(request.cx,request.b),(request.cx,545),(132,545),(132,running.b)],GRN)
    s.text(198,537,'cancel close',fill=GRN,anchor='middle')
    route([(82,running.b),(82,580),(520,580),(520,clean.b)],INK)
    s.text(313,573,'host failure',anchor='middle')
    lane(650,795,'The handle outlives the window')
    ended = state(708,'ended','run is over')
    release = process(207,708,166,'last release','retire the identity')
    stale = cf_el(s,'ext',418,708,228,'stale handle',['lookup fails before the query'],h=68)
    s.writes([R_(ended),L_(release)],INK)
    s.writes([R_(release),L_(stale)],INK)
    route([(clean.cx,clean.b),(clean.cx,628),(ended.cx,628),(ended.cx,ended.y)],ACC)
    s.text(352,621,'run ends',fill=ACC,anchor='middle')
    s.h = 814
    s.out('window-ownership.svg','Lifecycle states and the separate lifetime of a registered window handle.')


@figure
def handle_generation():
    s = FlowSvg()
    y = s.header('A delayed request for window B',
                 'The low 32 bits of gf_object identify a registry slot. '
                 'The high 32 bits identify the object that occupied it when the handle was issued.') + 7
    t = s.begin_band(y, 'HANDLE', 'value saved by the caller, before the last release')
    x0, x1 = 40, 640
    yy = t + 30
    for i in range(65):
        x = x0 + i * (x1 - x0) / 64
        s.poly([(x, yy - (9 if i % 8 == 0 else 4)), (x, yy)], MUTED, 1, arrow=False)
    for x, lab in [(40, '63'), (333, '32'), (348, '31'), (640, '0')]:
        s.text(x, yy - 15, lab, SZ, MUTED, 'end' if x == 333 else 'start' if x == 348 else 'middle')
    for left, name, hexval, fill in [(40, 'generation 7', '0x00000007', GRA), (340, 'slot 12', '0x0000000C', WRI)]:
        s.rect(left, yy, 300, 62, fill, LINE, 1)
        s.text(left + 150, yy + 24, name, SZ, INK, 'middle', True)
        s.text(left + 150, yy + 46, hexval, SZ, MUTED, 'middle', mono=True)
    s.end_band(yy + 76)
    mid = yy + 148
    s.reads([(190, yy + 62), (190, mid - 9)], AMB)
    s.reads([(490, yy + 62), (490, mid - 9)], ACC)
    s.text(180, mid - 34, 'compare with 7', SZ, AMB, 'end', True)
    s.text(500, mid - 34, 'find slot 12', SZ, ACC, 'start', True)
    # The selected slot stays fixed while its contents change.
    t = s.begin_band(mid - 8, 'REGISTRY', 'the same request at three points in time', at_bottom=True)
    for x, name in [(190, 'generation'), (319, 'contents'), (490, 'slot')]:
        s.text(x, t + 20, name, SZ, MUTED, 'middle', True)
    for i, (phase, gen, obj, result, fill, col) in enumerate([
            ('Retained', '7 = 7', 'window B', 'B found', PRE, GRN),
            ('Released', '7 ≠ 8', 'free', 'stale', BLK, RED),
            ('Reused', '7 ≠ 8', 'window C', 'stale', BLK, RED)]):
        cy = t + 35 + i * 59
        s.text(38, cy + 24, phase, SZ, INK, bold=True)
        for a, b, value, tint in [(151, 229, gen, fill), (229, 409, obj, WHITE), (451, 529, '12', WRI)]:
            _span(s, a, b, cy, value, tint, 38, bold=value != obj)
        s.poly([(451, cy + 19), (409, cy + 19)], ACC, 1.4)
        s.text(588, cy + 24, result, SZ, col, 'middle', True)
        if i < 2:
            s.poly([(190, cy + 38), (190, cy + 59)], MUTED)
    y = s.end_band(cy + 47) + 28
    y = s.para(L, y, 'The old handle still locates slot 12. Generation 7 cannot select window C. '
               'The registry returns GF_STATUS_STALE_HANDLE before the operation reaches C.')
    s.h = y + 4
    s.out('handle-generation.svg', 'A released handle for window B cannot address window C in the same registry slot.')


@figure
def callback_return():
    s = FlowSvg()
    s.header('Returning from a selection handler', 'A handler can change the selection or close the document. The lifetime record stays accessible even if the sender has been destroyed.')
    cf_lane_end(s, len(s.items), 96, 480)
    start = cf_el(s,'proc',34,117,154,'select',['commit the change'],mono=False,h=68)
    call = cf_el(s,'proc',248,117,161,'call_out',['emit the event'],h=68)
    handler = cf_el(s,'ext',469,117,177,'application',['run the handler'],h=68)
    for a,b in ((start,call),(call,handler)):
        s.writes([R_(a),L_(b)],INK)
    record = cf_el(s,'wire',34,265,154,'lifetime record',['held across the call'],h=66)
    check = cf_el(s,'proc',248,265,161,'survived()',['read the record'],h=66)
    active = cf_el(s,'proc',248,394,161,'is_alive()',['ask the sender'],h=66)
    s.text(122,230,'retain',fill=ACC)
    s.writes([(start.cx,start.b),(record.cx,record.y)],ACC)
    s.writes([R_(record),L_(check)],ACC)
    s.writes([(handler.cx,handler.b),(handler.cx,226),(check.cx,226),(check.cx,check.y)],INK)
    s.text(443,217,'handler returns',fill=MUTED,anchor='middle')
    s.writes([(check.cx,check.b),(active.cx,active.y)],GRN)
    s.text(342,367,'yes',fill=GRN)
    for box,title,desc in ((check,'destroyed','return immediately'),(active,'disposed','stop active work')):
        stop=cf_el(s,'wire',469,box.y,177,title,[desc],h=66)
        s.writes([R_(box),L_(stop)],INK)
        s.text(439,box.cy-9,'no',fill=MUTED,anchor='middle')
    now=cf_el(s,'proc',34,394,154,'read selection',['find the current row'],mono=False,h=66)
    s.writes([L_(active),R_(now)],GRN)
    s.text(218,active.cy-9,'yes',fill=GRN,anchor='middle')
    s.h=498
    s.out('callback-return.svg','After the callback, read the lifetime record before consulting the sender.')


@figure
def hybrid_io():
    s = FlowSvg()
    s.header('STXlib socket I/O', 'The operating system and the application can both put a stream on the next pass.')
    def box(x, y, w, title, detail, kind='proc'):
        return cf_el(s, kind, x, y, w, title, [detail], h=54, mono=False)

    def band(y, h, label):
        s.rect(20, y, 640, h, BAND, LINE, 8)
        s.text(34, y + 23, label, bold=True)
    band(81, 276, 'OPERATING SYSTEM')
    s.text(340,104,'I/O THREAD',anchor='middle',bold=True)
    s.text(646,104,'APPLICATION',anchor='end',bold=True)
    ep = box(34, 126, 154, 'Linux • epoll', 'ready for I/O', 'ext')
    cp = box(34, 195, 154, 'Windows • IOCP', 'I/O completed', 'ext')
    pub = box(492, 126, 154, 'producer', 'publish lanes')
    rel = box(492, 195, 154, 'consumer', 'return a grant')
    ready = s.node(238, 141, 204, 'stream masks', ['one bit per stream','per reason to run'], ACC, h=90)
    go = s.node(238, 281, 204, 'serve in rotation', ['one turn per stream'], INK, h=54)
    for start, end in [(R_(ep), L_(ready,-19)), (R_(cp), L_(ready,19)), (L_(pub), R_(ready,-19)), (L_(rel), R_(ready,19))]:
        x, y = start
        u, v = end
        dx = (u - x) * 0.42
        s.circle(x, y, 3, INK)
        s.items.append(f'<path d="M{x},{y} C{x+dx},{y} {u-dx},{v} {u},{v}" fill="none" '
                       f'stroke="{INK}" stroke-width="1.5" marker-end="url(#a{INK[1:]})"/>')
    s.writes([(ready.cx,ready.b),(ready.cx,go.y)],INK)
    s.writes([(go.x,go.cy),(213,go.cy),(213,263),(279,263),(279,ready.b)],ACC)
    s.lines(117,286,['read limit reached', 'keep readable'],anchor='middle',fill=ACC)
    s.writes([(go.r,go.cy),(467,go.cy),(467,263),(401,263),(401,ready.b)],PUR)
    s.lines(561,286,['window full', 'pause reads'],anchor='middle',fill=PUR)
    band(376, 164, 'RECEIVE')
    band(559, 222, 'SEND')
    def strip(x, y, parts):
        for w, name, fill in parts:
            s.rect(x, y, w, 36, fill, LINE, 0, 1.2)
            s.text(x + w / 2, y + 23, name, SZ, INK, 'middle', True)
            x += w
    strip(150, 442, [(108,'1   held',LEN_),(90,'2   ready',PUB),(98,'3   filling',CLA),(84,'free',WHITE)])
    s.text(34, 464, 'socket', bold=True)
    s.text(646, 464, 'display', anchor='end', bold=True)
    s.writes([(89,459),(118,459),(118,421),(446,421),(446,442)],ACC)
    s.text(282,412,'read new samples at the tail',fill=ACC,anchor='middle')
    s.writes([(204,478),(204,503),(554,503),(554,459),(579,459)],PUR)
    s.text(379,525,'view of the oldest block',fill=PUR,anchor='middle')
    s.text(34,640,'socket',bold=True)
    s.text(646,640,'producer',anchor='end',bold=True)
    strip(150, 618, [(95,'X₁',PUB),(95,'Y',LEN_),(95,'X₂',PUB),(95,'free',WHITE)])
    strip(150, 718, [(95,'X₁',PUB),(95,'X₂',PUB),(95,'Y',LEN_)])
    for x1, x2, col in [(197,197,AMB),(292,387,PUR),(387,292,AMB)]:
        d = f'M{x1},654 C{x1},690 {x2},682 {x2},718'
        for stroke, width in ((BAND, 6), (col, 1.7)):
            s.items.append(f'<path d="{d}" fill="none" stroke="{stroke}" stroke-width="{width}"/>')
        for x, v in [(x1,654),(x2,718)]:
            s.circle(x,v,3,col)
    s.writes([(150,736),(118,736),(118,636),(89,636)],INK)
    s.writes([(565,636),(543,636),(543,601),(388,601),(388,618)],ACC)
    s.circle(388,601,3,ACC)
    s.writes([(388,601),(197,601),(197,618)],ACC)
    s.text(335,592,'write X into two lanes',fill=ACC,anchor='middle')
    s.lines(463,731,['one gathered', 'write'],fill=MUTED)
    s.h=800
    s.out('hybrid-io.svg','STXlib socket I/O and one gathered write')


# ---------------------------------------------------------------- measured: releasing a window
@figure
def release_time():
    """reliability-memory.md "Time spent releasing a window": medians and longest of 21 runs."""
    s = Svg()
    y = s.header('Closing a large window stays inside one frame',
                 'Time to release a window and every control in it, against the number of '
                 'controls. M4, instrumented build (ASan, UBSan, checked borrows); median of 21 '
                 'runs, with the bar reaching the longest.')
    x0, x1 = 92, R - 8
    top, bot = y + 34, y + 334
    lx0, lx1 = math.log10(30), math.log10(10000)
    ly0, ly1 = math.log10(0.01), math.log10(40)
    X = lambda n: x0 + (math.log10(n) - lx0) / (lx1 - lx0) * (x1 - x0)
    Y = lambda ms: bot - (math.log10(ms) - ly0) / (ly1 - ly0) * (bot - top)
    # grid and axes
    for ms, lab in ((0.01, '0.01 ms'), (0.1, '0.1 ms'), (1, '1 ms'), (10, '10 ms')):
        s.poly([(x0, Y(ms)), (x1, Y(ms))], BAND, 1, arrow=False, check=False)
        s.text(x0 - 8, Y(ms) + 5, lab, fill=MUTED, anchor='end')
    for n, lab in ((100, '100'), (1000, '1,000'), (10000, '10,000')):
        s.poly([(X(n), top), (X(n), bot)], BAND, 1, arrow=False, check=False)
        s.text(X(n), bot + 22, lab, fill=MUTED, anchor='middle')
    s.poly([(x0, top), (x0, bot), (x1, bot)], LINE, 1.2, arrow=False, check=False)
    s.text((x0 + x1) / 2, bot + 46, 'controls in the window', fill=INK, anchor='middle')
    # frame budgets
    for ms, lab, col in ((16.7, 'one frame at 60 Hz: 16.7 ms', RED), (8.3, 'one frame at 120 Hz: 8.3 ms', AMB)):
        s.poly([(x0, Y(ms)), (x1, Y(ms))], col, 1.4, dash='6 4', arrow=False, check=False)
        s.text(x1 - 4, Y(ms) - 6, lab, fill=col, anchor='end')
    # one microsecond per control
    s.poly([(X(40), Y(0.040)), (X(9000), Y(9.0))], LINE, 1.2, dash='2 4', arrow=False, check=False)
    s.text(X(110), Y(0.110) - 12, '1 µs per control', fill=MUTED, anchor='end')
    # measurements: median, and the longest of 21
    pts = [(66, 0.063, 0.076, '0.063 ms'), (1041, 0.776, 1.380, '0.78 ms'), (4161, 4.211, 4.713, '4.2 ms')]
    s.poly([(X(n), Y(m)) for n, m, _, _ in pts], ACC, 2.2, arrow=False, check=False)
    for n, m, hi, lab in pts:
        s.poly([(X(n), Y(m)), (X(n), Y(hi))], ACC, 1.6, arrow=False, check=False)
        s.poly([(X(n) - 5, Y(hi)), (X(n) + 5, Y(hi))], ACC, 1.6, arrow=False, check=False)
        s.circle(X(n), Y(m), 4.5, ACC)
        right = n > 2000
        s.text(X(n) + (-12 if right else 10), Y(m) + (6 if right else 20), f'{n:,} controls: {lab}',
               fill=ACC, bold=True, anchor='end' if right else 'start')
    s.h = bot + 64
    s.out('release-time.svg', 'Time to release a window against its number of controls')


# ---------------------------------------------------------------- measured: allocator against mimalloc
@figure
def allocator_costs():
    """reliability-memory.md "Bounds on the work": STXlib proofs/REPORT.md, allocator performance row."""
    s = Svg()
    y = s.header('STXlib allocator: the cost of checking every release',
                 'Nanoseconds per allocate or release through stxlib::memory, against mimalloc 3.6.1 '
                 'without release checking. M4, macOS arm64, best of 7 in three runs; a bar spans '
                 'the reported range.')
    rows = [('pairs, 16 to 256 B', (3.7, 3.8), (3.0, 3.4)),
            ('pairs, 1 KiB', (3.7, 3.8), (3.8, 3.9)),
            ('256-byte batch', (3.75, 3.75), (4.15, 4.15)),
            ('4,096-block churn', (4.3, 4.3), (5.2, 5.5)),
            ('100,000-block churn', (16.0, 17.0), (13.9, 14.3))]
    fmt = lambda r: f'{r[0]:.2f}'.rstrip('0') if r[0] == r[1] else f'{r[0]:.1f} to {r[1]:.1f}'
    # legend
    lg = y + 22
    for x, col, lab in ((L, ACC, 'STXlib, checked'), (L + 190, LINE, 'mimalloc, unchecked')):
        s.poly([(x, lg - 5), (x + 26, lg - 5)], col, 7, arrow=False, check=False)
        s.text(x + 34, lg, lab, fill=INK)
    x0, x1 = 188, 520
    top = lg + 30
    rh = 52
    bot = top + rh * len(rows)
    vmax = 18.0
    X = lambda v: x0 + v / vmax * (x1 - x0)
    for v in (0, 5, 10, 15):
        s.poly([(X(v), top), (X(v), bot)], BAND, 1, arrow=False, check=False)
        s.text(X(v), bot + 22, f'{v} ns', fill=MUTED, anchor='middle')
    s.poly([(x0, top), (x0, bot)], LINE, 1.2, arrow=False, check=False)
    s.poly([(x0, bot), (x1, bot)], LINE, 1.2, arrow=False, check=False)
    for i, (name, ours, theirs) in enumerate(rows):
        cy = top + rh * i + rh / 2
        s.text(x0 - 12, cy + 5, name, fill=INK, anchor='end')
        for dy, r, col in ((-8, ours, ACC), (8, theirs, LINE)):
            a, b = X(r[0]), X(r[1])
            if b - a < 4:
                a, b = (a + b) / 2 - 2, (a + b) / 2 + 2
            s.poly([(a, cy + dy), (b, cy + dy)], col, 7, arrow=False, check=False)
            s.text(x1 + 14, cy + dy + 5, fmt(r), fill=ACC if col == ACC else MUTED, bold=col == ACC)
    s.text(x1 + 14, top - 10, 'ns', fill=MUTED)
    s.h = bot + 40
    s.out('allocator-costs.svg', 'STXlib allocator against unchecked mimalloc, nanoseconds per operation')


# ---------------------------------------------------------------- measured: checked against plain reads
@figure
def read_cost():
    """reliability-memory.md "Cost of an indexed read": the read rows of _static/memory-study/results.csv."""
    rows = []
    for line in (OUT.parents[1] / '_static' / 'memory-study' / 'results.csv').read_text().splitlines():
        f = line.split(',')
        if f[0] == 'read' and int(f[1]) >= 0:          # negative runs are warm-ups
            rows.append((float(f[2]), float(f[3])))
    plain = sorted(r[0] for r in rows)
    checked = sorted(r[1] for r in rows)
    med = lambda v: v[len(v) // 2]
    s = Svg()
    y = s.header('GUI.Forms checked borrows: the cost of an indexed read',
                 f'Nanoseconds per read over 4,096 integers, {len(rows)} runs each. M4, instrumented '
                 'build (ASan, UBSan, checked borrows). Each dot is one run.')
    x0, x1 = 150, R - 10
    top = y + 30
    rh = 56
    bot = top + 2 * rh
    vmax = 5.0
    X = lambda v: x0 + v / vmax * (x1 - x0)
    for v in range(6):
        s.poly([(X(v), top), (X(v), bot)], BAND, 1, arrow=False, check=False)
        s.text(X(v), bot + 22, f'{v} ns', fill=MUTED, anchor='middle')
    s.poly([(x0, top), (x0, bot), (x1, bot)], LINE, 1.2, arrow=False, check=False)
    for i, (name, vals, col) in enumerate((('plain span', plain, LINE), ('checked borrow', checked, ACC))):
        cy = top + rh * i + rh / 2
        s.text(x0 - 12, cy + 5, name, fill=INK, anchor='end')
        for k, v in enumerate(vals):
            s.circle(X(v), cy - 6 + (k % 3) * 6, 2.6, col)
        m = med(vals)
        s.poly([(X(m), cy - 14), (X(m), cy + 14)], INK, 1.6, arrow=False, check=False)
        lab = f'median {m:.3f} ns'
        if i == 0:
            s.text(X(m) + 12, cy + 5, lab, fill=INK, bold=True)
        else:
            s.text(X(m) - 12, cy + 5, lab, fill=ACC, bold=True, anchor='end')
    d = med(checked) - med(plain)
    s.text((X(med(plain)) + X(med(checked))) / 2, bot + 48, f'difference: {d:.2f} ns per read', fill=INK,
           anchor='middle', bold=True)
    s.h = bot + 64
    s.out('read-cost.svg', 'Nanoseconds per indexed read, plain span against checked borrow')


# ---------------------------------------------------------------- ownership: four references through one close
@figure
def reference_lifetimes():
    """ownership.md "What a reference preserves": what each reference still means at four moments."""
    s = Svg()
    y = s.header('What each reference still means',
                 'A list of rows in a window, one owner of it, and three other ways to reach it. '
                 'A handler reorders the list, then the window closes. Nothing is freed until step 3, '
                 'yet the borrowed view stops being valid at step 2.')
    OK, STALE, GONE = '#eaf6ec', '#ffeeee', '#eef1f4'
    lx, cx0, gap = L, L + 148, 8
    cw = (R - cx0 - 3 * gap) / 4
    cols = ['1  Lend a view', '2  A handler reorders the list', '3  The last owner is released',
            '4  The storage is collected']
    y += 22
    hy = y
    for i, c in enumerate(cols):
        x = cx0 + i * (cw + gap)
        s.para(x + cw / 2, y, c, cw - 6, SZ, INK, True, anchor='middle')
    y += 52
    rows = [
        ('The list', 'its owner', [
            (OK, GRN, 'Alive', ['generation 7']),
            (OK, GRN, 'Alive', ['generation 8', 'order changed']),
            (GONE, LINE, 'Destroyed', ['last owner gone']),
            (GONE, LINE, 'Gone', [])]),
        ('A borrowed view', 'checked build', [
            (OK, GRN, 'Valid', ['stamped 7']),
            (STALE, RED, 'Stale', ['a read refuses', 'bytes still there']),
            (GONE, LINE, 'Ended', []),
            (GONE, LINE, 'Ended', [])]),
        ('A weak reference', '', [
            (OK, GRN, 'Acquires', ['the list']),
            (OK, GRN, 'Acquires', ['the same list']),
            (STALE, RED, 'Fails', ['nothing to acquire']),
            (STALE, RED, 'Fails', [])]),
        ('The storage', 'allocator', [
            (WHITE, LINE, 'Allocated', []),
            (WHITE, LINE, 'Allocated', ['nothing freed']),
            (WHITE, LINE, 'Released', ['to its page']),
            (OK, GRN, 'Free', ['for the next allocation'])]),
    ]
    for name, sub, cells in rows:
        hs = []
        for fill, col, title, lines in cells:
            hs.append(len(lines) * LH + round(SZ * 1.3) + 12 + sum(len(wrap(t, cw - 18)) - 1 for t in lines) * LH)
        h = max(max(hs), 46)
        s.text(lx, y + h / 2 - (3 if sub else -5), name, SZ, INK, bold=True)
        if sub:
            s.text(lx, y + h / 2 + 15, sub, SZ, MUTED)
        for i, (fill, col, title, lines) in enumerate(cells):
            s.node(cx0 + i * (cw + gap), y, cw, title, lines, col, h, fill, tcol=col if col != LINE else INK)
        y += h + gap
    for i in range(1, 4):
        x = cx0 + i * (cw + gap) - gap / 2
        s.poly([(x, hy - 14), (x, y - gap)], LINE, 1, dash='3 4', arrow=False, check=False)
    s.h = y + 12
    s.out('reference-lifetimes.svg', 'What each kind of reference still means as a list is reordered and released')


# ---------------------------------------------------------------- memory: what closing a window does
@figure
def window_teardown():
    """reliability-memory.md "Time spent releasing a window": where the work goes."""
    s = Svg()
    y = s.header('What closing a window does',
                 'The order of the work on the window\'s thread, then the storage. '
                 'The tree is taken apart by a loop with one frame per level, not by recursion, so a deep tree cannot exhaust the stack.')
    y += 18
    steps = [('Close requested', ['the closing handler', 'can cancel']),
             ('Closed', ['the window leaves', 'its run']),
             ('Release the tree', ['a loop, one level', 'per frame']),
             ('Each child', ['goes before its own', 'children; weak links', 'expire']),
             ('Destroyed', ['when its last owner', 'goes; one held', 'elsewhere survives'])]
    n = len(steps)
    gap = 14
    bw = (R - L - gap * (n - 1)) / n
    boxes = []
    for i, (t, sub) in enumerate(steps):
        boxes.append(s.node(L + i * (bw + gap), y, bw, t, sub, ACC if i >= 2 else INK, 142))
        if i:
            x = L + i * (bw + gap)
            s.poly([(x - gap + 1, y + 71), (x - 1, y + 71)], LINE, 1.4)
    bh = max(b.h for b in boxes)
    x3 = L + 2 * (bw + gap)
    s.poly([(x3, y + bh + 10), (R, y + bh + 10)], ACC, 1.4, arrow=False, check=False)
    s.text((x3 + R) / 2, y + bh + 32, 'about 1 µs per control, measured', SZ, ACC, 'middle', bold=True)
    y += bh + 70
    s.text(L, y, 'Where each block of storage goes', SZ, INK, bold=True)
    y += 16
    half = (R - L - 16) / 2
    a = s.node(L, y, half, 'Freed on its own thread', ['set in the page owner\'s free map', 'reusable at once, no lock'], GRN, 84)
    b = s.node(L + half + 16, y, half, 'Freed from another thread', ['set in the page\'s remote map', 'collected later by the page owner'], PUR, 84)
    y += 84 + 18
    y = s.para(L, y, 'A renderer or worker that held the last reference to a buffer releases it on its own thread; '
                 'the block returns to the thread that allocated it without either thread waiting for the other.',
           R - L, SZ, MUTED)
    s.h = y + 8
    s.out('window-teardown.svg', 'The order of work when a window closes, and where its storage goes')


# ---------------------------------------------------------------- measured: one label on three hosts
@figure
def label_widths():
    """about-gui-forms.md "The same pixels on every host": work/docs-voice/text-widths.json, 13 px."""
    s = Svg()
    y = s.header('One label, measured by each host',
                 'Width in pixels of "Restore 14 files to Taxes 2025" at 13 px. Above: each host '
                 'with its own interface font. Below: the same Portsmouth file through each host\'s '
                 'engine, with each host\'s default hinting. GUI.Forms measures 209.9 px on every host.')
    x0, x1 = L + 262, R - 70
    lo, hi = 160, 225
    X = lambda w: x0 + (w - lo) / (hi - lo) * (x1 - x0)
    groups = [
        ('Each host\'s own interface font', [
            ('macOS, Core Text', 'SF', 181.829),
            ('Windows, DirectWrite', 'Segoe UI', 167.853),
            ('Windows, GDI', 'Segoe UI', 182.0),
            ('Linux, FreeType', 'DejaVu Sans', 198.0)]),
        ('The same Portsmouth file', [
            ('macOS, Core Text', '', 209.924),
            ('Windows, DirectWrite', '', 209.943),
            ('Windows, GDI', '', 218.0),
            ('Linux, FreeType', '', 209.0)]),
    ]
    y += 20
    top = y
    for gname, rows in groups:
        s.text(L, y + 4, gname, SZ, INK, bold=True)
        y += 26
        for name, font, w in rows:
            s.text(L + 10, y + 5, name + (f' · {font}' if font else ''), SZ, MUTED)
            s.poly([(x0, y), (X(w), y)], BAND, 6, arrow=False, check=False)
            s.circle(X(w), y, 5, ACC)
            s.text(X(w) + 10, y + 5, f'{w:.1f}', SZ, ACC, bold=True)
            y += 28
        y += 10
    bot = y - 10
    gx = X(209.924)
    s.poly([(gx, top - 8), (gx, bot)], GRN, 1.8, dash='5 4', arrow=False, check=False)
    s.text(gx, bot + 20, 'GUI.Forms, every host: 209.9', SZ, GRN, 'middle', bold=True)
    for w in (160, 180, 200, 220):
        s.text(X(w), bot + 44, f'{w} px', SZ, MUTED, 'middle')
    s.h = bot + 58
    s.out('label-widths.svg', 'Width of one label as measured by each host, against GUI.Forms')


@figure
def build_matrix():
    """anywhere-from-anywhere.md "Where it stands": the five hosts by the five targets.
    Read from docs/building/compile-anywhere.md "Hosts and targets"; a cell changes only
    when that table does."""
    s = Svg()
    y = s.header('Five hosts, five targets',
                 'Each row is the machine that compiles; each column is the program it '
                 'produces. All 25 cells working the same is the measure of done.')
    names = ['Linux x86-64', 'Linux arm64', 'Windows x86-64', 'Windows arm64', 'macOS arm64']
    states = {
        'works': ('works', '#eafaee', GRN, None),
        'daily': ('on main', '#eef4ff', BLU, None),
        'compiles': ('compiles', '#fff8e6', AMB, None),
        'proof': ('first proof', '#f6f0ff', PUR, None),
        'next': ('next', BAND, LINE, '4 3'),
    }
    grid = {
        (0, 0): 'works', (0, 4): 'proof',
        (1, 1): 'works',
        (2, 2): 'works',
        (3, 3): 'daily',
        (4, 4): 'works', (4, 2): 'compiles',
    }
    head_w = 128
    gap = 6
    cw = (R - L - head_w - gap * 4) / 5
    ch = 38
    y += 18
    s.text(L, y + 26, 'Host', SZ, MUTED, bold=True)
    for c, n in enumerate(names):
        cx = L + head_w + c * (cw + gap) + cw / 2
        os_name, arch = n.split(' ')
        s.text(cx, y + 8, os_name, SZ, INK, 'middle', bold=True)
        s.text(cx, y + 26, arch, SZ, MUTED, 'middle')
    y += 40
    for r, n in enumerate(names):
        s.text(L, y + ch / 2 + 5, n, SZ, INK, bold=True)
        for c in range(5):
            key = grid.get((r, c), 'next')
            label, fill, stroke, dash = states[key]
            x = L + head_w + c * (cw + gap)
            s.rect(x, y, cw, ch, fill, stroke, 5, 1.3, dash, check=False)
            s.text(x + cw / 2, y + ch / 2 + 5, label, SZ, stroke if key != 'next' else MUTED, 'middle',
                   bold=key != 'next')
        y += ch + gap
    y += 14
    legend = [
        ('works', 'built and tested in CI on every change'),
        ('on main', 'built and tested on every push to main'),
        ('compiles', 'the tree builds; running needs the target'),
        ('first proof', 'STXlib\'s mathematics built, run and matched'),
        ('next', 'not built yet'),
    ]
    lw = max(tw(label, SZ, True) for label, _ in legend)
    for key, (label, text) in zip(['works', 'daily', 'compiles', 'proof', 'next'], legend):
        _, fill, stroke, dash = states[key]
        s.rect(L, y - 11, 14, 14, fill, stroke, 3, 1.3, dash, check=False)
        s.text(L + 22, y, label, SZ, INK, bold=True)
        s.text(L + 22 + lw + 12, y, text, SZ, MUTED)
        y += 22
    s.h = y
    s.out('build-matrix.svg', 'Which of five hosts build which of five targets')


# ---------------------------------------------------------------- building on GUI.Forms (docs/build-on)
BO_GRN_BG, BO_AMB_BG = '#eafaee', '#fff8e6'


def _bo_down(s, x, y0, y1, col=LINE, label=None, side='right', dash=None):
    """A vertical arrow from y0 to y1 at x, with a label beside its middle."""
    s.poly([(x, y0), (x, y1)], col, 1.6, dash)
    if label:
        my = (y0 + y1) / 2 + 5
        if side == 'right':
            s.label(x + 8, my, label)
        else:
            s.label(x - 8, my, label, anchor='end')


@figure
def build_on_routes():
    s = Svg()
    y = s.header('Where a GUI.Forms program builds',
                 'The developer\'s machine and every CI job take the same prebuilt GUI.Forms SDK. Linux jobs run on '
                 'your own build host; jobs that must run on macOS or Windows stay on hosted runners.')
    gap = 14
    y = s.begin_band(y + 10, 'YOUR MACHINE')
    row1 = steps_row(s, L + 12, y, R - L - 24,
                     ['new-app: the app, its GUI.Forms pin, its first commit',
                      'build.py: fetch the prebuilt SDK, build, test',
                      'git push to a pull request'], gap)
    b1 = s.end_band(max(b.b for b in row1) + 6)

    y2 = b1 + 46
    y = s.begin_band(y2, 'GITHUB')
    row2 = steps_row(s, L + 12, y, R - L - 24,
                     ['Releases: SDK, object cache and runtime per platform',
                      'Job queue: one job per workflow job and matrix leg',
                      'Pull request: checks report here'], gap, arrows=False)
    b2 = s.end_band(max(b.b for b in row2) + 6)
    _bo_down(s, row1[2].cx, b1, y2 - 2, INK, 'push', 'left')
    pr, queue = row2[2], row2[1]
    s.poly([(pr.x - 1, pr.cy), (queue.r + 1, queue.cy)], INK, 1.6)

    y3 = b2 + 60
    col_w = (R - L - 24 - 2 * gap) / 3
    hw = 2 * col_w + gap + 24
    y = s.begin_band(y3, 'BUILD HOST (LINUX)', x=L, w=hw)
    host = steps_row(s, L + 12, y, hw - 24,
                     ['Runner slot: one job in one fresh container', 'Caches in RAM: Actions cache, ccache, images'],
                     gap, arrows=False)
    b3 = s.end_band(max(b.b for b in host) + 6)
    hx = L + hw + gap
    y = s.begin_band(y3, 'HOSTED', x=hx, w=R - hx)
    hosted = s.node(hx + 12, y, R - hx - 24, '', ['macOS and Windows jobs that run there'], LINE, h=host[0].h)
    b4 = s.end_band(hosted.b + 6)

    qx = queue.cx
    s.poly([(qx, queue.b), (qx, y3 - 2)], INK, 1.6)
    s.label(qx - 8, b2 + 48, 'Linux jobs', anchor='end')
    s.poly([(qx, b2 + 24), (hosted.cx, b2 + 24), (hosted.cx, y3 - 2)], INK, 1.6)
    s.label(hosted.cx - 8, b2 + 48, 'macOS, Windows', anchor='end')
    y = max(b3, b4) + 30
    y = s.para(L, y, 'Every job, wherever it runs, reads the release of the GUI.Forms build its pin names and reports its '
               'check to the pull request. A tree that passed once is not built again (GUI.Forms atomic cached CI).') + 6
    s.h = y - 6
    s.out(OUT.parents[1] / 'build-on' / 'diagrams' / 'build-on-routes.svg',
          'A developer machine pushes to GitHub; Linux jobs go to the build host, macOS and Windows jobs to hosted runners')


@figure
def atomic_ci_ladder():
    s = Svg()
    y = s.header('What a GUI.Forms CI job tries before it compiles',
                 'Each step asks whether this atom (tree, compiler, environment, platform) was already built and checked. '
                 'The first yes ends the climb.')
    steps = [
        ('Covered push', 'ci_main_coverage.py', 'The merged pull request\'s run passed this tree: take its result, build nothing.', GRN, BO_GRN_BG),
        ('Promotion', 'ci_promote.py', 'This tree passed on this platform: publish those exact bytes under main.', GRN, BO_GRN_BG),
        ('Exact reuse', 'ci_reuse.py', 'Same tree, compiler and environment passed: restore its archive, skip the build.', GRN, BO_GRN_BG),
        ('Warm caches', 'actions/cache, seed', 'Restore the nearest object cache; compile only the units whose hash changed.', AMB, BO_AMB_BG),
        ('Build', 'ci_build.py', 'Compile, check, pack the caches, write the receipt that makes this atom a yes next time.', INK, WHITE),
    ]
    SW, OX = 230, L + 230 + 56
    sy = y + 14
    prev = None
    for k, (name, tool, out, col, bg) in enumerate(steps):
        ol = wrap(out, R - OX - 24)
        h = max(56, len(ol) * LH + 18)
        b = s.rect(L, sy, SW, h, WHITE, INK, 6, 1.4)
        s.text(L + 12, sy + 24, f'{k + 1}  {name}', SZ, INK, bold=True)
        s.text(L + 12, sy + 24 + LH, tool, SZ, MUTED, mono=True)
        o = s.rect(OX, sy, R - OX, h, bg, col, 6, 1.6)
        s.lines(OX + 12, sy + (h - len(ol) * LH) / 2 + 13, ol, SZ, INK)
        s.poly([(L + SW, sy + h / 2), (OX - 2, sy + h / 2)], col, 1.6)
        s.label((L + SW + OX) / 2, sy + h / 2 - 6, 'yes' if k < 4 else 'run', col, 'middle')
        if prev is not None:
            _bo_down(s, L + 40, prev.b, sy - 2, LINE, 'no', 'right')
        prev = b
        sy += h + 34
    y = sy - 34 + 30
    y = _legend(s, y, [('nothing compiled', BO_GRN_BG), ('changed units compiled', BO_AMB_BG), ('full build', WHITE)])
    y = s.para(L, y + 14, 'Steps 1 and 2 run only on a push to main. A failed or unreadable lookup is a no, never a failed job.') + 6
    s.h = y - 6
    s.out(OUT.parents[1] / 'build-on' / 'diagrams' / 'atomic-ci-ladder.svg',
          'Five steps a CI job tries in order: covered push, promotion, exact reuse, warm caches, build')


@figure
def build_host_inside():
    s = Svg()
    y = s.header('Inside a GUI.Forms build host',
                 'One Linux machine, a CI user with no sudo and rootless podman. Each job gets a fresh container; '
                 'everything that should outlive a job is mounted into it.')
    q = s.node(L + 150, y + 10, R - L - 300, 'GitHub job queue', ['organization runner group'], INK)
    yb = q.b + 50
    y = s.begin_band(yb, 'RUNNER SLOTS', 'systemd user units of the CI user')
    gap = 14
    slots = steps_row(s, L + 12, y, R - L - 24,
                      ['Slot 1: mint a single-use registration, run one long job, repeat',
                       'Slot 2: the same, on its own cores',
                       'Small slot: short jobs, its own label'], gap, arrows=False)
    b1 = s.end_band(max(b.b for b in slots) + 6)
    s.poly([(q.cx, q.b), (q.cx, yb - 2)], INK, 1.6)
    s.label(q.cx + 8, (q.b + yb) / 2 + 5, 'one job per registration')

    y2 = b1 + 50
    y = s.begin_band(y2, 'JOB CONTAINER', 'one per job, from the slim job image, on its slot\'s cores')
    jobs = steps_row(s, L + 12, y, R - L - 24,
                     ['Runner and the job\'s steps', 'Build shims: phases, errors, hold'], gap, arrows=False)
    b2 = s.end_band(max(b.b for b in jobs) + 6)
    for sl in slots:
        s.poly([(sl.cx, b1), (sl.cx, y2 - 2)], INK, 1.6)
    s.label(slots[0].cx + 8, (b1 + y2) / 2 + 5, 'podman run')

    y3 = b2 + 50
    y = s.begin_band(y3, 'MOUNTED INTO EVERY JOB', 'read-only stores dashed')
    w4 = (R - L - 24 - 3 * 10) / 4
    items = [('Image store', ['RAM, loaded at boot'], True), ('Toolchain volume', ['keyed by toolchain.lock'], True),
             ('Cache in RAM', ['Actions cache server, ccache; saved to disk'], False),
             ('Work folder', ['on disk, removed with the job'], False)]
    hs = []
    for t, sub, ro in items:
        ls = [x for u in sub for x in wrap(u, w4 - 18)]
        hs.append(len(wrap(t, w4 - 18, SZ, True)) * 18 + len(ls) * LH + 12)
    hh = max(hs)
    stores = []
    for k, (t, sub, ro) in enumerate(items):
        stores.append(s.node(L + 12 + k * (w4 + 10), y, w4, t, sub, INK, hh, dash='5 4' if ro else None))
    b3 = s.end_band(max(b.b for b in stores) + 6)
    for jb in jobs:
        s.poly([(jb.cx, b2), (jb.cx, y3 - 2)], INK, 1.6)
    s.label(jobs[0].cx + 8, (b2 + y3) / 2 + 5, 'mounts')
    y = b3 + 30
    y = s.para(L, y, 'The cache server answers only the host and its containers. The machine keeps only caches and '
               'images; a replacement is one bootstrap script and two secrets.') + 6
    s.h = y - 6
    s.out(OUT.parents[1] / 'build-on' / 'diagrams' / 'build-host-inside.svg',
          'The GitHub queue feeds two long-job slots and a small-job slot; each runs a job container with four stores mounted')


@figure
def live_job_states():
    s = Svg()
    y = s.header('A failed job on a GUI.Forms build host',
                 'The job\'s check fails at once; the container stays, warm, for 20 minutes after its last activity.')
    gap = 30
    row = steps_row(s, L, y + 12, R - L,
                    ['Job runs its phases: configure, compile, test',
                     'A phase fails: one hilltop event with all its errors',
                     'Hold: check reports failure; container kept'], gap)
    hold = row[2]
    y2 = hold.b + 56
    half = (R - L - 20) / 2
    small = s.node(L, y2, half, 'Small fix, in place',
                   ['gf-job shell, edit, gf-job resume; gf-job publish gives the fix as commits'], INK)
    large = s.node(L + half + 20, y2, half, 'Larger fix, pushed',
                   ['the new run hands off; the held job adopts the new head'], INK, h=small.h)
    s.poly([(hold.cx, hold.b), (hold.cx, y2 - 24), (small.cx, y2 - 24), (small.cx, y2 - 2)], INK, 1.6)
    s.poly([(hold.cx, y2 - 24), (large.cx, y2 - 24), (large.cx, y2 - 2)], INK, 1.6)
    y3 = small.b + 50
    rerun = s.node(L + 60, y3, R - L - 120, 'Rerun the failed phases only',
                   ['ninja and ccache rebuild only what the fix changed'], GRN)
    s.poly([(small.cx, small.b), (small.cx, y3 - 2)], GRN, 1.6)
    s.poly([(large.cx, large.b), (large.cx, y3 - 2)], GRN, 1.6)
    y = rerun.b + 30
    y = s.para(L, y, 'Without either, the hold ends after 20 minutes of no activity, or with gf-job release, and the '
               'container is removed. At most two jobs hold on one host; past that a failure does not hold.') + 6
    s.h = y - 6
    s.out(OUT.parents[1] / 'build-on' / 'diagrams' / 'live-job-states.svg',
          'A failing phase holds the job; a small fix resumes in place, a pushed fix is adopted; only failed phases rerun')

# ================================================================ the browser host (running-in-a-browser.md)
WEB_MAIN, WEB_PROG, WEB_PRES, WEB_POOL = ORG, ACC, GRN, PUR


@figure
def web_routes():
    s = Svg()
    y = s.header('From a software framebuffer to the canvas: three routes',
                 'What each route does per frame. Grey: the routes Emscripten documents. Green: GUI.Forms.')
    cw = (R - L - 2 * 12) / 3
    cols = [
        ('Proxied WebGL', LINE, ['GL calls on the program thread', 'each call queued to the main thread',
                                 'the main thread runs them on its animation frame', 'canvas'],
         'every GL call crosses threads; the program waits for the main thread'),
        ('SDL framebuffer', LINE, ['frame in wasm memory', 'whole frame copied into an ImageData',
                                   'putImageData on the main thread', 'canvas'],
         'the whole frame copied twice, every frame, on the page\'s main thread'),
        ('GUI.Forms presenter', WEB_PRES, ['frame in shared memory', 'damage and moves in one record; the doorbell',
                                           'presenter: blits the moves, uploads the damage from the shared view',
                                           'its own animation frame draws; canvas'],
         'only changed pixels, one copy into the GPU; nothing drawn when idle'),
    ]
    y += 12
    bottoms = []
    for i, (title, col, steps, note) in enumerate(cols):
        x = L + i * (cw + 12)
        s.text(x + cw / 2, y + 16, title, SZ, INK if col == LINE else col, 'middle', True)
        by = y + 34
        prev = None
        for t in steps:
            b_ = s.node(x, by, cw, '', [t], col if col != LINE else LINE, 58, WHITE, False, 1.6 if col != LINE else 1.2,
                        subcol=INK)
            if prev is not None:
                s.writes([(x + cw / 2, prev), (x + cw / 2, b_.y)], col if col != LINE else MUTED)
            prev = b_.b
            by = b_.b + 20
        nb = s.para(x, by + 12, note, cw, SZ, col if col != LINE else MUTED)
        bottoms.append(nb)
    y = max(bottoms) + 14
    for t in ['A route Emscripten names: proxied contexts, -sOFFSCREENCANVAS_SUPPORT (the canvas pinned to one pthread) '
              'and -sOFFSCREEN_FRAMEBUFFER (a full-canvas blit at each commit). SDL\'s framebuffer is the route of a '
              'program that draws on the CPU.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-routes.svg', 'Three routes from a software framebuffer to the canvas: proxied WebGL, the SDL framebuffer, and the GUI.Forms presenter')


@figure
def web_threads():
    s = Svg()
    y = s.header('GUI.Forms in a browser: three threads over one memory',
                 'The program runs on a pthread; the browser\'s main thread and the presenter never wait. ' + LEGEND)
    # browser main thread: DOM input above the input queue, page services above the window manager
    y = s.begin_band(y + 8, 'BROWSER MAIN THREAD', 'never waits on the program', col=WEB_MAIN)
    w3 = (R - L - 24 - 2 * 10) / 3
    m = [s.node(L + 12 + i * (w3 + 10), y, w3, t, sub, WEB_MAIN, None) for i, (t, sub) in enumerate([
        ('DOM input', ['pointer, wheel, keys, IME, paste']),
        ('page services', ['choosers, links, clipboard, fetches']),
        ('page state', ['resize, scale, visibility, locale'])])]
    mb = s.end_band(max(b_.b for b_ in m) + 12)
    # program thread
    py = mb + 70
    y = s.begin_band(py, 'PROGRAM THREAD', col=WEB_PROG)
    w4 = (R - L - 24 - 3 * 10) / 4
    items = [('input queue', ['portable records']), ('window manager', ['turn, draw gate, compose']),
             ('window rasters', ['Skia and GUI.Forms kernels, SIMD128']), ('present record', ['rects, moves, atomic words'])]
    hh = max(len(wrap(t, w4 - 18, SZ, True)) * 18 + sum(len(wrap(x_, w4 - 18)) for x_ in sub) * LH + 12 for t, sub in items)
    p = [s.node(L + 12 + i * (w4 + 10), y, w4, t, sub, WEB_PROG, hh) for i, (t, sub) in enumerate(items)]
    for a_, b_ in zip(p, p[1:]):
        s.writes([(a_.r, a_.cy), (b_.x, b_.cy)], WEB_PROG)
    pb = s.end_band(y + hh + 12)
    # records and calls between the main thread and the program
    xr = p[0].r - 10
    s.writes([(xr, m[0].b), (xr, p[0].y)], WEB_MAIN)
    s.labels(xr - 8, mb + 28, ['gf_web_post_*', 'records'], WEB_MAIN, 'end')
    xc = (max(p[1].x, m[1].x) + min(p[1].r, m[1].r)) / 2
    s.writes([(xc, p[1].y), (xc, m[1].b)], WEB_PROG)
    s.label(xc + 8, mb + 48, 'gf_web_js_* calls, proxied', WEB_PROG)
    # pool (left) and presenter (right)
    qy = pb + 80
    half = (R - L - 10) / 2
    y = s.begin_band(qy, 'SHARED POOL', x=L, w=half, col=WEB_POOL)
    pool = s.node(L + 12, y, half - 24, 'STXlib threads', ['a frame split by estimated work; PNG decode and fit'], WEB_POOL)
    y2 = s.begin_band(qy, 'PRESENTER THREAD', x=L + half + 10, w=half, col=WEB_PRES)
    pres = s.node(L + half + 22, y2, half - 24, 'OffscreenCanvas, WebGL2',
                  ['callbacks only: the doorbell, its own animation frame'], WEB_PRES, pool.h)
    s.end_band(pres.b + 12)
    qb = s.end_band(pool.b + 12)
    # rasters -> pool, record <-> presenter
    xs = p[2].x + 24
    xp = pool.r - 30
    s.writes([(xs, p[2].b), (xs, pb + 22), (xp, pb + 22), (xp, pool.y)], WEB_PROG)
    xd = p[3].r - 24
    s.writes([(xd, p[3].b), (xd, pres.y)], WEB_PROG)
    s.labels(xd - 8, pb + 34, ['rings the', 'doorbell'], WEB_PROG, 'end')
    xl = p[3].x + 24
    s.writes([(xl, pres.y), (xl, p[3].b)], WEB_PRES)
    s.labels(xl - 8, pb + 44, ['releases;', 'posts records'], WEB_PRES, 'end')
    y = qb + 26
    for t in ['main is linked with PROXY_TO_PTHREAD: the program\'s loop, modal loops and dialog waits block on its thread, '
              'as on a desktop.',
              'Every thread shares one WebAssembly memory, a SharedArrayBuffer. The presenter reads the presented pixels '
              'in place: no frame travels in a message.',
              'A call that needs an answer or a user gesture (a chooser, a link, the clipboard) waits for the page\'s '
              'return; the others are posted.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-threads.svg', 'GUI.Forms in a browser: the program thread, the browser main thread and the presenter thread over one memory')


@figure
def web_frame_path():
    s = Svg()
    y = s.header('GUI.Forms in a browser: one frame to the screen',
                 'Each lane is a thread; a line between lanes is a crossing. Numbers follow the steps on the page.')
    lanes = [('BROWSER MAIN THREAD', L, 195, WEB_MAIN), ('PROGRAM THREAD', L + 205, 225, WEB_PROG),
             ('PRESENTER THREAD', L + 440, R - L - 440, WEB_PRES)]
    st = {
        1: (0, '1  input', 'a DOM event becomes a record in the input queue'),
        2: (1, '2  the turn', 'records to windows; settle, lay out; draw only while the surface takes a frame'),
        3: (1, '3  raster', 'damaged rectangles into the window raster, split by estimated work'),
        4: (1, '4  compose', 'one opaque window: present_from, no copy; else into one surface'),
        5: (1, '5  publish', 'rects and moves into the record; pending; ring the doorbell'),
        6: (2, '6  upload', 'moves as blits; texSubImage2D per rect from the shared heap'),
        7: (2, '7  release', 'pending cleared and notified; the release posted'),
        8: (2, '8  display', 'its own animation frame draws one quad'),
        9: (1, '9  receipts', 'held receipts acknowledged; the next paint may start'),
    }
    rows = [[1, 2], [3], [4], [5, 6], [9, 7], [8]]

    def need(k):
        lane, t, sub = st[k]
        w = lanes[lane][2] - 20 - 18
        return len(wrap(t, w, SZ, True)) * 18 + len(wrap(sub, w)) * LH + 12

    top = y + 10
    at = len(s.items)
    y = top + 40
    box = {}
    for row in rows:
        h = max(need(k) for k in row)
        for k in row:
            lane, t, sub = st[k]
            _, lx, lw, col = lanes[lane]
            box[k] = s.node(lx + 10, y, lw - 20, t, [sub], col, h)
        y += h + 30
    bottom = y - 8
    for name, lx, lw, col in lanes:
        s.rect(lx, top, lw, bottom - top, BAND, LINE, 8, 1.0, at=at)
        s.text(lx + 10, top + 24, name, SZ, col, bold=True)
    B = box
    s.writes([(B[1].r, B[1].cy), (B[2].x, B[2].cy)], WEB_MAIN)
    for a_, b_ in ((2, 3), (3, 4), (4, 5)):
        s.writes([(B[a_].cx, B[a_].b), (B[b_].cx, B[b_].y)], WEB_PROG)
    s.writes([(B[5].r, B[5].cy), (B[6].x, B[6].cy)], WEB_PROG)
    s.writes([(B[6].cx, B[6].b), (B[7].cx, B[7].y)], WEB_PRES)
    s.writes([(B[7].x, B[7].cy), (B[9].r, B[9].cy)], WEB_PRES)
    s.writes([(B[7].cx, B[7].b), (B[8].cx, B[8].y)], WEB_PRES)
    y = bottom + 26
    for t in ['From publish to release the program writes no presented pixel, so the presenter reads them in place; '
              'the browser\'s copy into GPU memory is the only copy.',
              'The program waits about one upload for the release, never a display frame. Damage that arrives meanwhile '
              'collects, and one paint covers it.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-frame-path.svg', 'GUI.Forms in a browser: one frame from an input event to the screen, across three threads')


@figure
def web_scroll_move():
    s = Svg()
    y = s.header('GUI.Forms in a browser: a scroll step on the texture',
                 'A scroll by whole device pixels is copied, not repainted; the copy happens on the GPU and only the exposed band is uploaded.')
    y += 10
    y = s.begin_band(y, 'PROGRAM THREAD', col=WEB_PROG)
    a = steps_row(s, L + 12, y, R - L - 24, ['raster scroll copy: the moved pixels stay', 'paint the exposed band only',
                                           'record: move {source, dx, dy} plus the band as a rect'], 16, WEB_PROG, INK)
    pb = s.end_band(a[0].b + 12)
    y = pb + 50
    s.writes([(a[2].cx, a[2].b), (a[2].cx, y)], WEB_PROG)
    s.label(a[2].cx + 8, pb + 30, 'doorbell', WEB_PROG)
    y = s.begin_band(y, 'PRESENTER THREAD', col=WEB_PRES)
    b = steps_row(s, L + 12, y, R - L - 24, ['blit the source into a scratch texture', 'blit the scratch back at the destination',
                                           'texSubImage2D the band from the shared heap', 'draw on the next animation frame'], 14, WEB_PRES, INK)
    bb = s.end_band(b[0].b + 12)
    y = bb + 26
    for t in ['WebGL2 does not blit within one texture, so a move takes two blits through the scratch texture, before the uploads. '
              'Moves past 8 in one present become rectangles to upload.',
              'Without the moves, a scroll step would upload the whole scrolled area.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-scroll-move.svg', 'A scroll step as two blits on the texture and an upload of the exposed band')


@figure
def web_presenter_variants():
    s = Svg()
    y = s.header('GUI.Forms in a browser: how the presenter is chosen',
                 'Once, at the start, from the page\'s features, never from the browser\'s name.')
    y += 12
    qw, vw = 260, 270
    qx, vx = L + 10, R - 270
    q1 = s.node(qx, y, qw, 'Does WebGL2 run on an OffscreenCanvas?', [], INK, 48)
    v1 = s.node(vx, q1.y, vw, 'legacy', ['the page\'s main thread uploads and draws'], WEB_MAIN)
    q2 = s.node(qx, max(q1.b, v1.b) + 40, qw, 'Can the canvas be transferred to a worker?', [], INK, 48)
    v2 = s.node(vx, q2.y, vw, 'bitmap', ['the presenter posts an ImageBitmap; the page shows the newest in a bitmaprenderer canvas'], TEAL)
    q3 = s.node(qx, max(q2.b, v2.b) + 40, qw, 'Does the presenter\'s worker have animation frames?', [], INK, 48)
    v3 = s.node(vx, q3.y - 30, vw, 'presenter', ['uploads and draws on its own animation frame'], WEB_PRES)
    v4 = s.node(vx, v3.b + 16, vw, 'page-paced', ['the page\'s animation frame rings the presenter'], WEB_PRES)
    for q, v, col in ((q1, v1, WEB_MAIN), (q2, v2, TEAL)):
        s.writes([(q.r, q.cy), (v.x, q.cy)] if v.y < q.cy < v.b else [(q.r, q.cy), (v.x - 20, q.cy), (v.x - 20, v.cy), (v.x, v.cy)], col)
        s.label(q.r + 8, q.cy - 8, 'no', col)
    for a_, b_ in ((q1, q2), (q2, q3)):
        s.writes([(a_.cx, a_.b), (a_.cx, b_.y)], INK)
        s.label(a_.cx + 8, a_.b + 24, 'yes', INK)
    s.writes([(q3.r, q3.cy - 10), (v3.x - 20, q3.cy - 10), (v3.x - 20, v3.cy), (v3.x, v3.cy)], WEB_PRES)
    s.writes([(q3.r, q3.cy + 10), (v4.x - 40, q3.cy + 10), (v4.x - 40, v4.cy), (v4.x, v4.cy)], WEB_PRES)
    s.label(q3.r + 6, q3.cy - 16, 'yes', WEB_PRES)
    s.label(q3.r + 6, q3.cy + 30, 'no', WEB_PRES)
    y = max(v4.b, q3.b) + 26
    for t in ['Every variant uploads through WebGL2 from the shared heap. The presenter wakes by Atomics.waitAsync on '
              'the doorbell where the browser has it, and by a call proxied to its thread otherwise.',
              'A pool with no worker left for the presenter is presented as legacy. For tests: gf-present= and gf-wake= '
              'in the page\'s query.']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-presenter-variants.svg', 'The four presenter variants and the page features that choose them')


@figure
def web_startup():
    s = Svg()
    y = s.header('GUI.Forms in a browser: from the page shell to the first frame',
                 'What runs in parallel at the start, and what is already done at build time.')
    y += 10
    y = s.begin_band(y, 'BUILD TIME', col=INK)
    a = steps_row(s, L + 12, y, R - L - 24, ['themes baked by theme_check --bake (FIXED_THEME)', 'inline styles compiled',
                                           'theme compiler left out by the linker', '.gz copies beside the files'], 12, LINE, INK)
    bb = s.end_band(a[0].b + 12)
    y = bb + 30
    y = s.begin_band(y, 'THE PAGE STARTS', 'in parallel, the moment shell.js runs', col=WEB_MAIN)
    b = steps_row(s, L + 12, y, R - L - 24, ['compileStreaming of the module', 'preload of the loader', 'isolation check',
                                           'page.json, then the asset packs'], 12, WEB_MAIN, INK, arrows=False)
    pb = s.end_band(b[0].b + 12)
    y = pb + 50
    s.writes([(b[0].cx, b[0].b), (b[0].cx, y)], WEB_MAIN)
    s.label(b[0].cx + 8, pb + 30, 'Module.instantiateWasm', WEB_MAIN)
    y = s.begin_band(y, 'THE PROGRAM STARTS', col=WEB_PROG)
    c = steps_row(s, L + 12, y, R - L - 24, ['main on its worker (PTHREAD_POOL_DELAY_LOAD: the pool loads behind)', 'first window, themes ready',
                                           'pictures decode and fit on the pool', 'first frame reaches the canvas: shown'], 12, WEB_PROG, INK)
    cb = s.end_band(c[0].b + 12)
    y = cb + 26
    for t in ['A window is shown at its first frame. Past its ceiling (300 ms by default) the whole window is painted at '
              'once and shown with that frame (first-frame-slow); if that paint presents nothing, with its backdrop.',
              'First present with baked themes: 249 to 296 ms from navigation (headless Chrome on an Apple M4, 1280 × 900 at 2×, '
              'local server).']:
        y = s.para(L, y, t) + 6
    s.h = y - 6
    s.out('web-startup.svg', 'The page start: build-time work, the parallel start of the page, and the program\'s first frame')



# ================================================================ the languages (form-language.md, theme-reference/)
@figure
def language_pipeline():
    s = Svg()
    y = s.header('Where each document is checked',
                 'The build reports every defect together, with file, line and column; a few are known only when the control is made.')
    y += 10
    y = s.begin_band(y, 'YOU WRITE', col=INK)
    w3 = (R - L - 24 - 2 * 12) / 3
    docs = [s.node(L + 12 + i * (w3 + 12), y, w3, t, sub, col, None, mono=False) for i, (t, sub, col) in enumerate([
        ('settings.form', ['urn:gui-forms:form:1: objects, properties, bindings, layout declarations'], ACC),
        ('stepper.control', ['urn:gui-forms:control:1: a composite control and its behavior'], PUR),
        ('a theme package', ['CSS-family sheets: palette, rules, motion'], GRN)])]
    hb = max(d.b for d in docs)
    b1 = s.end_band(hb + 12)
    y = b1 + 46
    y = s.begin_band(y, 'THE BUILD CHECKS', col=INK, at_bottom=True)
    chk = [s.node(L + 12 + i * (w3 + 12), y, w3, t, sub, col, None) for i, (t, sub, col) in enumerate([
        ('form compiler', ['grammar, names, values, bindings, layout declarations: E801 to E831, E999', 'writes <stem>_form.hpp'], ACC),
        ('form compiler --control', ['declarations, expressions, cross-checks: E900 to E925, W950', 'writes the composite class'], PUR),
        ('theme check', ['lexical, structure, selectors, values: E101 to E701, E999, W codes', 'compiles or bakes the package'], GRN)])]
    for d, c, col in zip(docs, chk, (ACC, PUR, GRN)):
        s.writes([(d.cx, d.b), (d.cx, c.y)], col)
    b2 = s.end_band(max(c.b for c in chk) + 12)
    y = b2 + 46
    y = s.begin_band(y, 'WHEN THE CONTROL IS MADE', col=INK, at_bottom=True)
    run = s.node(L + 12, y, R - L - 24, 'initialize_component, or the generated window\'s constructor',
                 ['makes each object, sets its properties in document order, resolves images (refused: E811), '
                  'binds the sources and converters (refused: E819)'], ACC)
    s.writes([(chk[0].r - 24, chk[0].b), (chk[0].r - 24, run.y)], ACC)
    s.writes([(chk[1].r - 24, chk[1].b), (chk[1].r - 24, run.y)], PUR)
    b3 = s.end_band(run.b + 12)
    y = b3 + 22
    y = s.para(L, y, 'A theme reaches the controls through the application\'s theme, not through the form: a form names '
               'each object\'s role with classes, and the theme selects them.') + 6
    s.h = y - 6
    s.out('language-pipeline.svg', 'Form, control and theme documents: what the build checks and what is checked when the control is made')


@figure
def theme_declaration_classes():
    s = Svg()
    y = s.header('How the theme compiler reads a declaration\'s name',
                 'Asked in order, first match wins. Green: compiled. Amber: dropped with a warning, the sheet survives. '
                 'Red: an error, the theme is refused.')
    y += 12
    qw = 330
    ow = R - L - qw - 40
    ox = L + qw + 40
    steps = [
        ('starts with --', 'a custom property', GRN),
        ('primitive, opacity, scale, translate, mix-blend-mode, isolation', 'an engine property', GRN),
        ('font, effect, effect-primary, effect-secondary', 'a text role or an effect', GRN),
        ('backdrop, backdrop-filter, band-*', 'a surface property (window, popup)', GRN),
        ('in the material table', 'a material or recipe property', GRN),
        ('a transition or animation property', 'motion', GRN),
        ('another background-, border-, mask-, outline- or transition- name', 'E999: the theme is refused', RED),
        ('a CSS name the language leaves out (width, padding, grid-*, transform-origin...)', 'W107: the declaration is dropped', AMB),
        ('a parameter of the primitive this rule selects', 'a primitive parameter', GRN),
        ('anything else', 'W101: the declaration is dropped', AMB),
    ]
    prev = None
    for q, o, col in steps:
        qb = s.node(L, y, qw, '', [q], INK, 40, subcol=INK)
        ob = s.node(ox, qb.y, ow, o, [], col, qb.h)
        s.writes([(qb.r, qb.cy), (ob.x, qb.cy)], col)
        if prev is not None:
            s.writes([(L + 24, prev), (L + 24, qb.y)], MUTED)
        prev = qb.b
        y = qb.b + 14
    y += 8
    y = s.para(L, y, 'A left-out CSS name is still a parameter when the rule\'s primitive has a parameter of that name '
               '(width, margin-x). A name a step admits can still be refused for its value (E4xx), its place (W107 in :root '
               'or on a surface) or its primitive (E402).') + 6
    s.h = y - 6
    s.out('theme-declaration-classes.svg', 'The order in which the theme compiler classifies a declaration name, and what happens to each class')


@figure
def theme_cascade():
    s = Svg()
    y = s.header('The theme cascade, lowest first',
                 'A higher level wins whatever the specificity; within one level the more specific selector wins, then the later rule.')
    y += 10
    levels = [
        ('built_in', 'the built-in recipe: no rule writes it', LINE),
        ('base_sheet', 'the GUI.Forms base sheet', ACC),
        ('user_theme', 'the user\'s theme', TEAL),
        ('theme_sheet', 'every rule of the program\'s package', GRN),
        ('class_rule', 'rules written as C++ data', PUR),
        ('stable_id_rule', 'rules written as C++ data', PUR),
        ('inline_style', 'a control\'s own style', ORG),
        ('important_base_sheet', '!important in the base sheet', ACC),
        ('important_user_theme', '!important in the user\'s theme', TEAL),
        ('important_theme_sheet', '!important in the package', GRN),
        ('forced_high_contrast', 'the engine\'s high-contrast pass', RED),
        ('important_inline_style', '!important in a control\'s own style', ORG),
    ]
    bw = 230
    rows = []
    for name, what, col in reversed(levels):
        b = s.node(L, y, bw, name, [], col, 34, mono=True)
        s.text(L + bw + 16, b.cy + 5, what, SZ, INK)
        rows.append(b)
        y = b.b + 6
    s.poly([(L + bw + 6, rows[-1].b), (L + bw + 6, rows[0].y)], INK, 1.6)
    y += 16
    y = s.para(L, y, 'While forced high contrast is on, every color is the pass\'s: only important inline declarations '
               'that are not colors stand above it.') + 6
    y = s.para(L, y, 'Nothing inherits by default: each part resolves from its own matching rules over its built-in recipe. '
               'color: inherit and font: inherit are the two ways to take a parent\'s value.') + 6
    s.h = y - 6
    s.out('theme-cascade.svg', 'The twelve cascade levels of a GUI.Forms theme, lowest first, with what writes each')


@figure
def theme_selector_anatomy():
    s = Svg()
    y = s.header('A theme selector, piece by piece',
                 'Every rule names one part of one kind of control. Specificity counts ids, then classes and states, then types and parts.')
    y += 20
    parts = [('#settings\\.root', 'an ancestor: id', ACC, 'ids 1'),
             ('>', 'child', MUTED, ''),
             ('button', 'the control type', GRN, 'types 1'),
             ('.primary', 'a class', PUR, 'classes 1'),
             ('::part(face)', 'the part', GRN, 'types 1'),
             (':hover', 'a state', PUR, 'classes 1')]
    size = 17
    full = ''.join(t for t, *_ in parts).replace('>', ' > ')
    total = tw(full, size, mono=True)
    x0 = (L + R - total) / 2
    base = y + 20
    s.text(x0, base, full, size, INK, 'start', True, True)
    x = x0
    k = 0
    for t, lab, col, spec in parts:
        piece = ' > ' if t == '>' else t
        w = tw(piece, size, mono=True)
        if col != MUTED:
            s.poly([(x + 2, base + 10), (x + w - 2, base + 10)], col, 2.4, arrow=False, check=False)
            ly = base + 32 + (k % 2) * 44
            s.labels(x + w / 2, ly, [lab, spec], col, 'middle')
            k += 1
        x += w
    y = base + 120
    y = s.para(L, y, 'Specificity (1, 2, 2). :where() counts nothing; :is() and :not() count as their most specific '
               'argument. At most 8 ancestors; an ancestor holds a type, an id, classes or *.') + 6
    s.h = y - 6
    s.out('theme-selector-anatomy.svg', 'A theme selector broken into ancestor, combinator, type, class, part and state, with its specificity')


@figure
def theme_filter_stages():
    s = Svg()
    y = s.header('The order a material draws its filter',
                 'The material draws a filter in these stages, left to right. Most orders are admitted; the filter entry lists the refused ones.')
    y += 14
    w4 = (R - L - 3 * 24) / 4
    stages = [('color stages', ['brightness, contrast, grayscale, hue-rotate, invert, opacity, saturate, sepia, fill'], ACC),
              ('color table', ['duotone, tritone or an @filter; one only'], PUR),
              ('drop shadow', ['drawn beneath the part; one only'], GRN),
              ('blur', ['blur()'], TEAL)]
    hh = max(len(wrap(t, w4 - 18, SZ, True)) * 18 + sum(len(wrap(x_, w4 - 18)) for x_ in sub) * LH + 12 for t, sub, _ in stages)
    bs = [s.node(L + i * (w4 + 24), y, w4, t, sub, col, hh) for i, (t, sub, col) in enumerate(stages)]
    for a_, b_ in zip(bs, bs[1:]):
        s.writes([(a_.r, a_.cy), (b_.x, b_.cy)], INK)
    y = max(b.b for b in bs) + 30
    y = s.para(L, y, 'Refused, E405 (the filter entry lists every case):',
               R - L, SZ, RED, True) + 8
    w2 = (R - L - 12) / 2
    refused = ['drop-shadow() after blur()', 'opacity() after drop-shadow()',
               'saturate() after duotone()', 'a second drop-shadow()']
    for k, t in enumerate(refused):
        b = s.node(L + (k % 2) * (w2 + 12), y, w2, '', [t], RED, 36, subcol=INK, dash='5 4', sw=1.2)
        if k % 2:
            y = b.b + 10
    y += 8
    y += 6
    y = s.para(L, y, 'filter: saturate(0.6) drop-shadow(0 1px 2px #00000060) brightness(1.1) is admitted: a per-channel color '
               'stage after the shadow (brightness, contrast, invert) recolors the shadow too.') + 6
    s.h = y - 6
    s.out('theme-filter-stages.svg', 'The four stages a material draws its filter in, and the orders the compiler refuses')

if __name__ == '__main__':
    import sys
    for name, fn in FIGS.items():
        if len(sys.argv) < 2 or name in sys.argv[1:]:
            fn()

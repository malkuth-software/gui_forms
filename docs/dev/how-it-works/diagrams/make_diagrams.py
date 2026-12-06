from pathlib import Path
import html
OUT = Path(__file__).resolve().parent
INK, MUTED, LINE, BAND, ACC, AMB, WHITE = '#1f2328', '#57606a', '#8c959f', '#f6f8fa', '#0b57d0', '#9a6700', '#ffffff'
FONT = "font-family=\"-apple-system, 'Segoe UI', Helvetica, Arial, sans-serif\""
MONO = "font-family=\"ui-monospace, 'SF Mono', Consolas, monospace\""

class Svg:
    def __init__(self, w, h):
        self.w, self.h, self.items = w, h, []
    def rect(self, x, y, w, h, fill=WHITE, stroke=LINE, r=6, sw=1.2, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ''
        self.items.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"{d}/>')
    def text(self, x, y, s, size=13, fill=INK, anchor='middle', weight='400', mono=False):
        f = MONO if mono else FONT
        self.items.append(f'<text x="{x}" y="{y}" {f} font-size="{size}" fill="{fill}" text-anchor="{anchor}" font-weight="{weight}">{html.escape(s)}</text>')
    def box(self, x, y, w, h, lines, fill=WHITE, stroke=LINE, size=12.5, color=INK, weight='400', mono=False, sub=None):
        self.rect(x, y, w, h, fill, stroke)
        n = len(lines) + (len(sub) if sub else 0)
        lh = size + 4
        top = y + h / 2 - (n * lh) / 2 + size
        for i, s in enumerate(lines):
            self.text(x + w / 2, top + i * lh, s, size, color, 'middle', weight, mono)
        if sub:
            for j, s in enumerate(sub):
                self.text(x + w / 2, top + (len(lines) + j) * lh, s, size - 1.5, MUTED)
    def line(self, pts, color=LINE, sw=1.4, dash=None, arrow=True):
        d = f' stroke-dasharray="{dash}"' if dash else ''
        m = ' marker-end="url(#a)"' if arrow else ''
        p = ' '.join(f'{x},{y}' for x, y in pts)
        self.items.append(f'<polyline points="{p}" fill="none" stroke="{color}" stroke-width="{sw}"{d}{m}/>')
    def out(self, name, title):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="{self.w}" height="{self.h}" role="img" aria-label="{html.escape(title)}">'
                f'<defs><marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{LINE}"/></marker></defs>'
                f'<rect width="{self.w}" height="{self.h}" fill="{WHITE}"/>')
        (OUT / name).write_text(head + '\n' + '\n'.join(self.items) + '\n</svg>\n')

# ---------------- diagram 1: window loop
s = Svg(1120, 1010)
s.text(40, 40, 'GUI.Forms window loop', 20, INK, 'start', '600')
s.text(40, 62, 'One native window, one retained tree. Its UI thread loop calls in; every entry ends in collect; a frame begins only there.', 13, MUTED, 'start')
# OS band
s.rect(40, 84, 1040, 56, BAND)
s.text(560, 108, 'UI thread loop', 14, INK, 'middle', '600')
s.text(560, 127, 'macOS: AppKit run loop  ·  Windows: host loop over Win32 messages, bounded turns  ·  Linux: host step over X11 events  ·  tests: explicit pump', 12.5, MUTED)
# entries
ex = [40, 216, 392, 568, 744, 920]; ew = 160; ey = 176; eh = 62
ent = [(['input and', 'window events'], None), (['dispatch wake'], ['begin_invoke / invoke']), (['paint, schedule,', 'live-surface wake'], None),
       (['wake timer'], ['armed at next_wake()']), (['display tick'], ['only while wanted']), (['draw request'], ['OS, for asked region'])]
for x, (l, sub) in zip(ex, ent):
    s.line([(x + ew / 2, 140), (x + ew / 2, ey)])
    s.box(x, ey, ew, eh, l, WHITE, INK, 12.5, INK, '600', False, sub)
# dispatch boxes
dy = 286; dh = 74
s.box(40, dy, 160, dh, ['HostSession::dispatch'], WHITE, LINE, 12, INK, '600', True, ['Window dispatch:', 'one event, to completion'])
s.box(216, dy, 160, dh, ['drain_posted_work()'], WHITE, LINE, 12, INK, '600', True, ['one FIFO snapshot,', 'at most 1,024'])
s.line([(120, ey + eh), (120, dy)]); s.line([(296, ey + eh), (296, dy)])
# collect
cy = 408; ch = 96
s.rect(40, cy, 868, ch, BAND, INK)
s.text(56, cy + 22, 'COLLECT', 13, INK, 'start', '700')
s.text(130, cy + 22, 'every entry ends here', 12, MUTED, 'start')
steps = [['1  poll', 'frame schedule'], ['2  publish', 'accessibility'], ['3  take_damage'], ['4  take', 'scroll copies'], ['5  ask OS', 'to redraw'], ['6  start display', 'tick if wanted'], ['7  arm', 'wake timer']]
sx = 56; sw_ = 115
for i, t in enumerate(steps):
    hl = i == 2
    s.box(sx + i * (sw_ + 5), cy + 34, sw_, 50, t, WHITE, ACC if hl else LINE, 12, ACC if hl else INK, '600' if hl else '400', hl)
for x in (120, 296): s.line([(x, dy + dh), (x, cy)])
for x in (472, 648, 824): s.line([(x, ey + eh), (x, cy)])
# redraw request arrow up to draw entry
s.line([(56 + 4 * 120 + 57, cy + 84), (56 + 4 * 120 + 57, cy + ch + 14), (928, cy + ch + 14), (928, ey + eh + 4)], LINE, 1.4, '5 4')
s.text(900, cy + ch + 30, 'asks OS to redraw region', 11.5, MUTED, 'end')
# prepare
py = 566; ph = 150
s.rect(40, py, 868, ph, WHITE, ACC)
s.text(56, py + 22, 'FRAME PREPARATION', 13, ACC, 'start', '700')
s.text(215, py + 22, 'detail::FrameSequence::prepare_frame(), made by Window or SubSurface per call; inside take_damage and again at draw', 12, MUTED, 'start')
pst = [('settle', 'Evaluation'), ('resolve', 'Acquisition'), ('layout', 'Evaluation'), ('draw order', 'Production'), ('describe', 'Production'), ('present', 'Acquisition'), ('plan', 'Production'), ('region', 'Production')]
pw = 96; gap = 9; px = 56
for i, (t, layer) in enumerate(pst):
    x = px + i * (pw + gap)
    s.box(x, py + 40, pw, 46, [t], BAND, LINE, 13, INK, '600')
    s.text(x + pw / 2, py + 104, layer, 11, MUTED)
    if i: s.line([(x - gap, py + 63), (x, py + 63)])
s.text(56, py + 134, 'driven by per-control bits (resolve_owed, describe_owed, present_owed): cost follows what changed', 11.5, MUTED, 'start')
s.line([(56 + 2 * 120 + 57, cy + 84), (56 + 2 * 120 + 57, py)], ACC)
# draw
wy = 760; wh = 110
s.rect(40, wy, 1040, wh, BAND, INK)
s.text(56, wy + 22, 'DRAW AND PRESENT', 13, INK, 'start', '700')
dst = ['open frame', 'scroll copies', 'live frame copies', 'paint from plan', 'close frame', 'present', 'receipt']
dw = 134; dg = 11; dx = 56
for i, t in enumerate(dst):
    x = dx + i * (dw + dg)
    s.box(x, wy + 38, dw, 46, [t], WHITE, LINE, 12.5)
    if i: s.line([(x - dg, wy + 61), (x, wy + 61)])
s.text(56, wy + 102, 'Generation: select items, generate pixels (open frame to close frame)', 11.5, MUTED, 'start')
s.text(780, wy + 102, 'Emission: buffers, presentation, pacing', 11.5, MUTED, 'start')
s.line([(944, ey + eh), (944, wy)])
# side notes
s.rect(956, 408, 124, 96, WHITE, LINE, 6, 1.2, '4 3')
for i, t in enumerate(['Nothing owed:', 'no redraw asked,', 'no timer armed.', 'Window sleeps.']):
    s.text(1018, 432 + i * 18, t, 11.5, MUTED if i else INK, 'middle', '400' if i else '600')
s.rect(956, 566, 124, 150, WHITE, LINE, 6, 1.2, '4 3')
for i, t in enumerate(['A write:', 'value changes now,', 'mark recorded,', 'one paint wake.', 'No layout and', 'no paint at a write.']):
    s.text(1018, 592 + i * 19, t, 11.5, MUTED if i else INK, 'middle', '400' if i else '600')
s.text(40, 902, 'Native entries are declared fail-fast edges (call_failing_fast). Layers: Interaction (entries, dispatch), Evaluation, Acquisition, Production, Generation, Emission.', 12, MUTED, 'start')
s.text(40, 922, 'Hidden window (occluded or minimised): size, raster and pictures kept; motion jumps to its end; only non-resting UI timers wake it.', 12, MUTED, 'start')
s.text(40, 942, 'Live surface publishing alone: row copy of changed rows plus repaint of what sits above; no describe, no layout.', 12, MUTED, 'start')
s.text(40, 982, 'Source: gui_forms 942c5f6bd. Entries shown are macOS\'s; Windows and Linux carry same work under their own edges.', 11, MUTED, 'start')
s.out('window-loop.svg', 'GUI.Forms window loop')

# ---------------- diagram 2: press and release
s = Svg(1120, 970)
s.text(40, 40, 'One primary press and release', 20, INK, 'start', '600')
s.text(40, 62, 'Left: order emerges from Win32 messages per control window. Right: one specified order per window, same on every host.', 13, MUTED, 'start')
def column(x, title, sub, color, groups):
    s.rect(x, 84, 500, 800, BAND)
    s.text(x + 20, 112, title, 15, color, 'start', '700')
    s.text(x + 20, 131, sub, 12, MUTED, 'start')
    y = 150
    for gname, rows in groups:
        s.text(x + 20, y + 14, gname, 12, MUTED, 'start', '600')
        y += 24
        for kind, t, note in rows:
            ev = kind == 'e'
            s.rect(x + 20, y, 460, 34, WHITE, color if ev else LINE, 5, 1.6 if ev else 1.0)
            s.text(x + 34, y + 22, t, 12.5, color if ev else INK, 'start', '700' if ev else '400', ev)
            if note: s.text(x + 466, y + 22, note, 11, MUTED, 'end')
            y += 40
        y += 8
wf = [('press', [('s', 'WM_LBUTTONDOWN queued for target control HWND', ''),
                 ('s', 'DispatchMessage → that control\'s WndProc', ''),
                 ('s', 'focus: WM_KILLFOCUS / WM_SETFOCUS sent', 'nested WndProc calls'),
                 ('e', 'Enter  GotFocus  LostFocus  Leave', 'documented mouse order'),
                 ('e', 'Validating  Validated', 'cancel: later messages in flight'),
                 ('s', 'capture set', ''),
                 ('e', 'MouseDown', '')]),
      ('release', [('s', 'WM_LBUTTONUP → WndProc', ''),
                   ('e', 'Click', 'control still captured'),
                   ('e', 'MouseClick', ''),
                   ('e', 'MouseUp', 'last'),
                   ('s', 'capture released → WM_CAPTURECHANGED', 'sent'),
                   ('e', 'MouseCaptureChanged', '')]),
      ('later', [('s', 'WM_PAINT per HWND when queue is empty', 'OnPaintBackground, OnPaint')])]
gf = [('press', [('s', 'host normalises → dispatch_pointer', 'queued if describing'),
                 ('s', 'interaction state notes event', 'state before events'),
                 ('s', 'target: captured control, else hit test', 'forces dirty layout'),
                 ('e', 'pointer preview, root → target', 'handled ends route'),
                 ('s', 'request_focus: old control validates', 'cancel consumes press'),
                 ('e', 'old: LostFocus, Leave;  new: Enter, GotFocus', 'old ends before new begins'),
                 ('s', 'pressed set, pointer captured', ''),
                 ('e', 'MouseDown', 'then bubble to root')]),
      ('release', [('s', 'pressed cleared, capture released', 'before any handler'),
                   ('e', 'pointer preview', ''),
                   ('e', 'MouseUp', 'suppress_click cancels rest'),
                   ('e', 'Click', 'control already released'),
                   ('e', 'MouseClick', ''),
                   ('e', 'activation: on_activate, clicked', 'buttons'),
                   ('e', 'MouseCaptureChanged', '')]),
      ('after dispatch', [('s', 'collect → settle → frame, if a mark owes one', 'whole window, once')])]
column(40, 'Windows Forms', 'typical; position of focus and capture varies by control class', AMB, wf)
column(580, 'GUI.Forms', 'route_pointer; manifests/abi/interaction_order.json', ACC, gf)
s.text(40, 912, 'Windows Forms column: Microsoft\'s documented orders (mouse: MouseDown, Click, MouseClick, MouseUp; focus by mouse: Enter, GotFocus, LostFocus, Leave, Validating, Validated).', 11.5, MUTED, 'start')
s.text(40, 932, 'GUI.Forms column: physical events, then derived events, then activation (ADR-003 amendment, 2026-11-12). Focus order from SurfaceRoot::request_focus.', 11.5, MUTED, 'start')
s.out('press-and-release.svg', 'One press and release in Windows Forms and GUI.Forms')

# ---------------- diagram 3: theme, control, resolver, presenter
# Horizontal layers. Every line starts at whoever names and ends at what it names:
# solid = writes or creates, dashed = reads. Nothing starts at a store.
GRN, PUR = '#1a7f37', '#8250df'
s = Svg(1430, 1140)
def label(x, y, text, color=MUTED, anchor='middle', size=11.3, weight='400'):
    w = len(text) * size * 0.54 + 8
    x0 = x - w / 2 if anchor == 'middle' else (x - 4 if anchor == 'start' else x - w + 4)
    s.items.append(f'<rect x="{x0:.1f}" y="{y - size}" width="{w:.1f}" height="{size + 5}" fill="{WHITE}" opacity="0.94"/>')
    s.text(x, y, text, size, color, anchor, weight)
def node(x, y, w, h, name, sub, col):
    s.rect(x, y, w, h, WHITE, col, 7, 2.0)
    s.text(x + w / 2, y + 24, name, 13.5, col, 'middle', '700')
    for j, line in enumerate(sub): s.text(x + w / 2, y + 43 + j * 15, line, 10.8, MUTED)
def band(y, h, title, sub):
    s.rect(40, y, 1350, h, BAND, LINE, 8, 1.0)
    s.text(56, y + 24, title, 12.5, INK, 'start', '700')
    for j, line in enumerate(sub): s.text(56, y + 44 + j * 15, line, 10.8, MUTED, 'start')
    s.line([(184, y + 10), (184, y + h - 10)], LINE, 1.0, None, False)
def path(pts, col, reads=False):
    d = ' stroke-dasharray="6 4"' if reads else ''
    s.items.append(f'<defs><marker id="m{col[1:]}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{col}"/></marker></defs>')
    pp = ' '.join(f'{x},{y}' for x, y in pts)
    s.items.append(f'<polyline points="{pp}" fill="none" stroke="{col}" stroke-width="1.7"{d} marker-end="url(#m{col[1:]})"/>')
s.text(40, 40, 'GUI.Forms: theme, control, resolver, presenter', 20, INK, 'start', '600')
s.text(40, 62, 'Every line starts at whoever names and ends at what it names. Solid: writes or creates. Dashed: reads. Stores (rule tables, Record, resolved state) name nothing.', 12.5, MUTED, 'start')
band(88, 132, 'SPECIFICATION', ['theme: how things look', 'form: what exists', 'neither names', 'the other'])
band(290, 150, 'INSTANTIATION', ['one window:', 'a retained tree;', 'each control carries', 'a tracker Record'])
band(520, 100, 'RESOLVED STATE', ['kept per control in its', 'Record: tracker storage,', 'ranked above control'])
band(710, 136, 'ACCUMULATION', ['part of no visible', 'structure; may name', 'every layer above'])
band(916, 96, 'DISPLAY', [])
start = len(s.items)
# band A
tx = 56
for k, n in enumerate(['built-in', 'library pack', 'project theme', 'user theme', 'inline code']):
    x = tx + k * 128
    s.rect(x, 150, 118, 44, WHITE, AMB, 6, 1.6)
    s.text(x + 59, 177, n, 12, AMB, 'middle', '600')
    if k: path([(x - 10, 172), (x, 172)], AMB)
path([(tx + 4 * 128 + 118, 172), (716, 172)], AMB)
s.text(56, 132, 'THEME: later layer overrides earlier; within a layer, specificity (ID, class and state, type and part)', 11.3, AMB, 'start', '600')
node(716, 142, 130, 60, 'rule tables', ['compiled, per part'], AMB)
node(980, 142, 244, 60, 'FORM, program code', ['what exists: type, ID, classes, inline style'], ACC)
# band B
BY = 335; BB = BY + 64
node(56, BY, 190, 64, 'WINDOW, its root', ['theme in force, media facts,', 'activity, scale; settles'], INK)
node(400, BY, 190, 64, 'CONTAINER', ['a control; lays out', 'its children'], ACC)
node(660, BY, 210, 64, 'CONTROL', ['anatomy, parts, states, values,', 'its own logic'], ACC)
node(940, BY, 284, 64, 'its tracker RECORD', ['own · granted · style marks · layout', 'parts slot'], PUR)
path([(246, BY + 32), (400, BY + 32)], INK); label(323, BY + 24, 'owns its tree')
path([(590, BY + 20), (660, BY + 20)], ACC); path([(590, BY + 46), (660, BY + 46)], ACC, True)
label(625, BY - 8, 'grants values and room', ACC); label(625, BY + 82, 'reads desired room', ACC)
path([(870, BY + 32), (940, BY + 32)], ACC); label(905, BY + 24, 'writes', ACC)
# state band
node(430, 552, 580, 56, 'style place · recipe per part and state · plan per part · font · clarity · activity reading', ['reached through product::part_recipe, part_plan, part_font, canvas_look'], PUR)
# band C
CY = 752
node(150, CY, 250, 82, 'RESOLVER', ['oversees state update', 'transparent state engine: renews', 'what others query'], AMB)
node(820, CY, 360, 82, 'PRESENTER', ['oversees painting; walks what is owed', 'ThemeEngine draws each part from its plan', 'keeps composites per control'], GRN)
# band D
node(560, 944, 200, 50, 'picture per control', [], INK)
node(800, 944, 180, 50, 'window plan', [], INK)
node(1020, 944, 180, 50, 'pixels', [], INK)
path([(760, 969), (800, 969)], INK); path([(980, 969), (1020, 969)], INK)
# lines. Program creates controls.
path([(1102, 202), (1102, 274), (765, 274), (765, BY)], ACC); label(934, 266, 'instantiates', ACC)
# resolver reads upward: rules, window facts, control facts
path([(330, CY), (330, 256), (781, 256), (781, 202)], AMB, True); label(556, 248, 'reads rules, in cascade order', AMB)
path([(175, CY), (175, BB)], AMB, True)
label(168, 474, 'reads media facts, activity,', AMB, 'end'); label(168, 490, 'text scale, theme in force', AMB, 'end')
path([(365, CY), (365, 468), (700, 468), (700, BB)], AMB, True); label(533, 460, 'reads own facts, content marks, place among ancestors', AMB)
# resolver writes resolved state
path([(388, CY), (388, 580), (430, 580)], AMB); label(396, 668, 'writes (renews)', AMB, 'start', 11.3, '700')
# window root reads activity reading at settle
path([(215, BB), (215, 594), (430, 594)], INK, True); label(222, 512, 'reads activity', INK, 'start'); label(222, 528, 'reading at settle', INK, 'start')
# control reads its look
path([(800, BB), (800, 552)], ACC, True)
label(812, 458, 'reads recipes, plans, fonts for its parts:', ACC, 'start'); label(812, 474, 'its look, only here', ACC, 'start')
# presenter reads state and specification, writes pictures
path([(900, CY), (900, 608)], GRN, True); label(892, 668, 'reads plan and recipe', GRN, 'end'); label(892, 684, 'of each part it draws', GRN, 'end')
path([(1082, CY), (1082, BB)], GRN, True)
label(1092, 458, 'reads retained specification:', GRN, 'start'); label(1092, 474, 'parts in paint order,', GRN, 'start'); label(1092, 490, 'covers, commands', GRN, 'start')
path([(1000, CY + 82), (1000, 888), (660, 888), (660, 944)], GRN); label(830, 880, 'writes pictures; old against new gives exact region', GRN)
content = s.items[start:]
s.items[start:] = ['<g transform="translate(150,0)">'] + content + ['</g>']
# notes
s.text(40, 1046, 'Data returns to a control without the control depending on resolver: results are written into its Record (tracker ranks above control) and read from there. product:: calls are declared beside Control and defined in resolver code.', 11.5, MUTED, 'start')
s.text(40, 1066, 'Checked by tools/check_layers.py against manifests/layers.toml: theme and tracker name no control; resolver names every layer. Upward pairs that remain are named exceptions held at baseline (E1 control and its root, E2 window back link, E7 theme declarations).', 11.5, MUTED, 'start')
s.text(40, 1086, 'Windows Forms has no such layers: a control owns a handle, paints itself in OnPaint from live state, and reads system colours or VisualStyleRenderer directly.', 11.5, MUTED, 'start')
s.text(40, 1112, 'Source: gui_forms 942c5f6bd; roles as agreed 2026-12-03. Parts slot is filled by a control\'s paint routine, run by its root at describe. Presenter box from run_present_engine and theme engine header.', 11, MUTED, 'start')
s.out('look-hierarchy.svg', 'GUI.Forms: theme, control, resolver, presenter')

# ---------------- diagram 4: marks and frame bits (matrix)
s = Svg(1180, 640)
s.text(40, 40, 'GUI.Forms: what each kind of write owes a frame', 20, INK, 'start', '600')
s.text(40, 62, 'A write records bits by kind. Settle turns them into owed work; each engine walks only its own bits. Empty cell: nothing owed, nothing runs.', 12.5, MUTED, 'start')
cols = [('resolve', 'resolve_owed', AMB), ('layout', 'measure, arrange', ACC), ('describe', 'describe_owed', ACC), ('present only', 'present_owed', GRN), ('hit test', 'flag', MUTED), ('semantics', 'generation', MUTED)]
rows = [('value or state look', 'invalidation::paint_only', [0, 0, 1, 0, 0, 0]),
        ('state mark: hover, focus, focus cue', 'invalidate_states', [0, 0, 2, 2, 0, 0]),
        ('what parts are made of: class, style, theme, font, colours', 'invalidation::content', [1, 0, 1, 0, 0, 0]),
        ('size or text', 'invalidation::bounds, text_content', [0, 1, 1, 0, 1, 1]),
        ('enabled', 'invalidation::enabled', [0, 0, 1, 0, 1, 1]),
        ('focus', 'invalidation::focus', [0, 0, 1, 0, 0, 1]),
        ('focusability', 'invalidation::focusability', [0, 0, 0, 0, 1, 1]),
        ('transition step, ambient frame, engine input', 'mark_present_again', [0, 0, 0, 1, 0, 0])]
LX, CX0, CW, RY0, RH = 40, 520, 104, 150, 50
for c, (name, sym, col) in enumerate(cols):
    x = CX0 + c * CW
    s.text(x + CW / 2, 108, name, 13, col if col != MUTED else INK, 'middle', '700')
    s.text(x + CW / 2, 126, sym, 10.5, MUTED, 'middle', '400', True)
s.line([(LX, RY0 - 10), (CX0 + len(cols) * CW, RY0 - 10)], LINE, 1.2, None, False)
for r, (what, sym, cells) in enumerate(rows):
    y = RY0 + r * RH
    if r % 2 == 0: s.rect(LX, y - 6, CX0 + len(cols) * CW - LX, RH - 4, BAND, BAND, 4, 0)
    s.text(LX + 12, y + 14, what, 12.8, INK, 'start', '600')
    s.text(LX + 12, y + 31, sym, 10.8, MUTED, 'start', '400', True)
    for c, v in enumerate(cells):
        cx = CX0 + c * CW + CW / 2; cy = y + 18
        col = cols[c][2] if cols[c][2] != MUTED else INK
        if v == 1: s.items.append(f'<circle cx="{cx}" cy="{cy}" r="8" fill="{col}"/>')
        if v == 2: s.items.append(f'<circle cx="{cx}" cy="{cy}" r="7.5" fill="{WHITE}" stroke="{col}" stroke-width="2"/>')
s.text(CX0 + 3 * CW, RY0 + RH + 22, 'or', 11.5, MUTED, 'middle')
s.text(40, 572, 'Hollow: decided once at settle from final state. Outcomes: nothing; a remembered picture for that state made current (present only); or a paint mark (describe).', 11.5, MUTED, 'start')
s.text(40, 592, 'describe: control paint routine runs once and its picture is kept.  present only: picture recorded again from retained specification; routine not run.', 11.5, MUTED, 'start')
s.text(40, 618, 'Source: gui_forms 942c5f6bd: dirty.hpp, tracker/segment/segment.hpp, SurfaceRoot::mark_dirty, settle_touch. A control not shown defers its description until shown.', 11, MUTED, 'start')
s.out('marks-and-bits.svg', 'What each kind of write owes a frame')

# ---------------- diagram 5: live surface between producer and window
s = Svg(1430, 900)
s.text(40, 40, 'GUI.Forms live surface: producer, buffer pool, window', 20, INK, 'start', '600')
s.text(40, 62, 'Lines start at whoever names and end at what it names. Solid: writes. Dashed: reads. Pool names nothing: no callbacks into producer or window code, no tree, no input.', 12.5, MUTED, 'start')
band(88, 122, 'PRODUCER', ['its own thread;', 'never blocks,', 'never sleeps'])
band(270, 140, 'LIVE SURFACE', ['2 to 8 buffers,', 'default 3;', 'premultiplied BGRA8;', 'whole frames only'])
band(480, 136, 'WINDOW', ['UI thread;', 'per present tick,', 'per registered', 'surface'])
band(690, 90, 'DISPLAY', [])
start = len(s.items)
# producer
node(56, 118, 200, 56, 'try_acquire_write()', ['empty lease: no buffer free'], ACC)
node(300, 118, 200, 56, 'write changed pixels', ['rest equals previous frame'], ACC)
node(544, 118, 200, 56, 'publish(damage)', ['one whole frame'], ACC)
node(940, 118, 284, 56, 'LiveSurfacePacer', ['wait_for_frame · display_time · idle / arm'], ACC)
path([(256, 146), (300, 146)], ACC); path([(500, 146), (544, 146)], ACC)
# pool
node(56, 300, 230, 60, 'buffer: presenting', ['generation 41, on screen'], PUR)
node(330, 300, 230, 60, 'buffer: granted', ['generation 42, waits for a tick'], PUR)
node(604, 300, 230, 60, 'buffer: being written', ['generation 43, write lease held'], PUR)
node(940, 300, 284, 60, 'presentation record', ['generation shown, display timing'], PUR)
s.text(760, 388, 'each buffer: free  →  being written  →  granted  →  presenting  →  free', 11.5, PUR, 'middle', '600')
# window
node(56, 508, 190, 80, 'CONTROL', ['draw_live_surface in on_paint;', 'registered once;', 'not described per frame'], INK)
node(290, 512, 200, 72, 'present tick', ['acquire_for_presentation:', 'newest frame and its region'], GRN)
node(530, 512, 210, 72, 'place', ['destination; clip minus', 'what is drawn above it'], GRN)
node(780, 512, 180, 72, 'copy', ['changed rows, if promised', 'opaque; else blended'], GRN)
node(1000, 512, 224, 72, 'report', ['notify_presented', '(generation, timing)'], GRN)
path([(246, 548), (290, 548)], INK); label(268, 500, 'registers', INK)
path([(490, 548), (530, 548)], GRN); path([(740, 548), (780, 548)], GRN); path([(960, 548), (1000, 548)], GRN)
# display
node(770, 712, 200, 50, 'window raster', ['then what is above is repainted'], INK)
node(1030, 712, 160, 50, 'screen', [], INK)
path([(970, 737), (1030, 737)], INK)
# cross lines: producer -> pool
path([(120, 174), (120, 230), (660, 230), (660, 300)], ACC); label(330, 222, 'takes a free buffer', ACC)
path([(400, 174), (400, 250), (720, 250), (720, 300)], ACC); label(560, 266, 'writes pixels', ACC)
path([(700, 174), (700, 204), (800, 204), (800, 300)], ACC); label(810, 240, 'grants it: frame is published', ACC, 'start')
path([(1082, 174), (1082, 300)], ACC, True); label(1092, 232, 'reads generation shown', ACC, 'start'); label(1092, 248, 'and display timing', ACC, 'start')
# window -> pool
path([(420, 512), (420, 440), (460, 440), (460, 360)], GRN, True); label(470, 428, 'reads newest frame, takes its region', GRN, 'start')
path([(330, 512), (330, 462), (170, 462), (170, 360)], GRN); label(250, 454, 'retires older, frees buffers', GRN)
path([(1112, 512), (1112, 360)], GRN); label(1122, 428, 'writes generation shown', GRN, 'start'); label(1122, 444, 'and display timing', GRN, 'start')
path([(870, 584), (870, 712)], GRN); label(880, 652, 'copies rows', GRN, 'start')
content = s.items[start:]
s.items[start:] = ['<g transform="translate(150,0)">'] + content + ['</g>']
s.text(40, 806, 'Inventory pacing (default): producer starts whenever a buffer is free; up to 2 frames ahead of screen with three buffers; an untaken frame stays granted until next tick.', 11.5, MUTED, 'start')
s.text(40, 826, 'Display pacing: producer starts once its last frame was shown (or after one and a half refreshes); one frame in flight; a newer frame replaces an untaken one.', 11.5, MUTED, 'start')
s.text(40, 846, 'Drawn above a live surface and kept: overlay-plane controls, overlay attachments, and controls painted after it in tree order. A skipped frame\'s damage is folded into next one taken.', 11.5, MUTED, 'start')
s.text(40, 872, 'Source: gui_forms 942c5f6bd: live_surface headers, guide pages, LIVE_SURFACE_CONTROL_POINT.md. Not read: LiveSurfaceState code.', 11, MUTED, 'start')
s.out('live-surface.svg', 'GUI.Forms live surface: producer, buffer pool, window')

# ---------------- diagram 6: seven layers beside Windows Forms
s = Svg(1430, 900)
s.text(40, 40, 'GUI.Forms: seven layers', 20, INK, 'start', '600')
s.text(40, 62, 'From a thing coming to exist to its pixels on a screen. Right column: what Windows Forms has at same point.', 12.5, MUTED, 'start')
s.text(200, 92, 'GUI.Forms', 12.5, ACC, 'start', '700'); s.text(1000, 92, 'Windows Forms', 12.5, AMB, 'start', '700')
layers = [
 ('INSTANTIATION', 'things come to exist', None, ['form document', 'program code', 'controls: anatomy, states, logic', 'tracker Record per control', 'attach to a root', 'one native window'],
  ['one HWND per control', 'new Control(), CreateHandle']),
 ('INTERACTION', 'things are done to them', 'loops', ['native entries', 'one dispatch, to completion', 'posted work', 'timers', 'property writes', 'marks recorded, by kind'],
  ['WndProc per control', 'message queue; sent messages nest']),
 ('EVALUATION', 'what that means is decided', 'loops', ['settle: marks merge, state decided once', 'layout: what is dirty', 'theme engine: part plans'],
  ['layout at each write', 'unless SuspendLayout is held']),
 ('ACQUISITION', 'information is gathered', 'loops', ['resolver renews resolved state', 'control reads its look there', 'presenter gathers kept products'],
  ['none', 'SystemColors, fonts, VisualStyleRenderer read at paint']),
 ('PRODUCTION', 'drawing is yielded, as data', 'triggered', ['describe: paint routine, once', 'retained specification', 'picture per control: paint list', 'window plan', 'exact region'],
  ['OnPaint draws now', 'through Graphics, from live state']),
 ('GENERATION', 'pixels are made', 'follows', ['select items from plan', 'blitters: fill, pixels, coverage', 'generators: shape, gradient, shadow, glyphs', 'no control code'],
  ['GDI+ or GDI', 'inside that same OnPaint call']),
 ('EMISSION', 'pixels reach a screen', 'managed', ['window raster to OS', 'receipt: revision presented', 'live-surface buffers', 'inventory or display pacing', 'goes out opaque'],
  ['update region per HWND', 'optional DoubleBuffered blit; DWM composes']),
]
tagcol = {'loops': ACC, 'triggered': GRN, 'follows': GRN, 'managed': PUR}
y = 104; H = 92; G = 10
loop_top = loop_bot = None
for name, sub, tag, chips, wf in layers:
    s.rect(40, y, 1350, H, BAND, LINE, 8, 1.0)
    s.text(56, y + 26, name, 12.5, INK, 'start', '700')
    s.text(56, y + 45, sub, 10.8, MUTED, 'start')
    if tag:
        s.text(56, y + 70, tag, 11.5, tagcol[tag], 'start', '700')
        if tag == 'loops':
            if loop_top is None: loop_top = y + 14
            loop_bot = y + H - 14
    s.line([(190, y + 10), (190, y + H - 10)], LINE, 1.0, None, False)
    cx, cy = 204, y + 16
    for c in chips:
        w = len(c) * 6.5 + 22
        if cx + w > 968: cx, cy = 204, cy + 36
        s.rect(cx, cy, w, 28, WHITE, ACC, 5, 1.3)
        s.text(cx + w / 2, cy + 19, c, 11.8, INK)
        cx += w + 8
    s.line([(984, y + 10), (984, y + H - 10)], LINE, 1.0, None, False)
    for j, line in enumerate(wf): s.text(1000, y + 36 + j * 18, line, 12, AMB if j == 0 else MUTED, 'start', '600' if j == 0 else '400')
    y += H + G
# loop bracket over the three looping layers
s.text(40, y + 14, 'loops: per event, with no frame.   triggered: when a host entry collects and finds work owed.   follows: draws that region from kept pictures.   managed: by host and by pacing, never by application code.', 11.5, MUTED, 'start')
s.text(40, y + 38, 'Source: gui_forms 942c5f6bd; layer names and control flow are GUI.Forms\' owner\'s. Windows Forms column from general knowledge of that framework.', 11, MUTED, 'start')
s.h = int(y + 56)
s.out('seven-layers.svg', 'Seven layers of GUI.Forms beside Windows Forms')

# ---------------- diagram 7: inventory mechanism (timelines computed from the slot rules)
s = Svg(1430, 1050)
FREE, WRI, GRA, PRE, BLK = '#ffffff', '#cfe0ff', '#ffe2a8', '#bfe6c8', '#f3d6d6'
s.text(40, 40, 'GUI.Forms inventory: how a live surface\'s buffers pace a producer', 20, INK, 'start', '600')
s.text(40, 62, 'Each buffer is always in one state, held by one side: free → writing → granted → presenting → free. Producer is bounded by free buffers, never by a clock.', 12.5, MUTED, 'start')
lx = 40
for name, col in [('free', FREE), ('writing (producer holds)', WRI), ('granted (published, waits for a tick)', GRA), ('presenting (window holds)', PRE), ('producer waits: refused a buffer, or held by its pacer', BLK)]:
    s.rect(lx, 78, 18, 14, col, LINE, 2, 1.0); s.text(lx + 24, 90, name, 11.5, INK, 'start'); lx += len(name) * 6.4 + 54
X0, X1 = 250, 1380
def strip(y, title, sub, tmax, rows, screen, ticks, blocked, note):
    sc = (X1 - X0) / tmax
    s.text(40, y + 16, title, 13.5, INK, 'start', '700')
    s.text(40 + len(title) * 8.0 + 14, y + 16, '; '.join(sub), 11.5, MUTED, 'start')
    ry = y + 48
    names = list(rows.keys()) + ['on screen']
    for r, name in enumerate(names):
        yy = ry + r * 30
        s.text(X0 - 10, yy + 17, name, 11.5, MUTED, 'end')
        segs = rows[name] if name in rows else screen
        if name == 'on screen':
            for (a, b, g) in screen:
                s.rect(X0 + a * sc, yy + 2, (b - a) * sc, 22, '#eef1f4', INK, 2, 1.0)
                s.text(X0 + (a + b) / 2 * sc, yy + 18, g, 11.5, INK, 'middle', '600')
        else:
            s.rect(X0, yy + 2, X1 - X0, 22, FREE, LINE, 2, 0.8)
            for (a, b, st, g) in segs:
                col = {'w': WRI, 'g': GRA, 'p': PRE}[st]
                s.rect(X0 + a * sc, yy + 2, (b - a) * sc, 22, col, LINE, 2, 0.8)
                if (b - a) * sc > 26: s.text(X0 + (a + b) / 2 * sc, yy + 18, g, 11, INK)
    by = ry + len(names) * 30
    s.text(X0 - 10, by + 15, 'producer', 11.5, MUTED, 'end')
    for (a, b) in blocked:
        s.rect(X0 + a * sc, by + 2, (b - a) * sc, 18, BLK, LINE, 2, 0.8)
    for tk in ticks:
        x = X0 + tk * sc
        s.line([(x, ry - 4), (x, by + 22)], INK, 1.0, '3 3', False)
        s.text(x, ry - 8, f'tick {tk:.1f}'.replace('.0', ''), 9.5, MUTED)
    s.text(X0, by + 38, note, 11.3, MUTED, 'start')
T = 100 / 6
# 1: inventory, 24 ms frames, 60 Hz
strip(112, 'Inventory, slow producer', ['24 ms per frame, 60 Hz display', 'three buffers'], 125,
      {'buffer A': [(0, 2 * T, 'p', 'g1'), (48, 72, 'w', 'g4'), (72, 5 * T, 'g', 'g4'), (5 * T, 100, 'p', 'g4'), (120, 125, 'w', 'g7')],
       'buffer B': [(0, 24, 'w', 'g2'), (24, 2 * T, 'g', 'g2'), (2 * T, 50, 'p', 'g2'), (72, 96, 'w', 'g5'), (96, 100, 'g', 'g5'), (100, 125, 'p', 'g5')],
       'buffer C': [(24, 48, 'w', 'g3'), (48, 50, 'g', 'g3'), (50, 5 * T, 'p', 'g3'), (96, 120, 'w', 'g6'), (120, 125, 'g', 'g6')]},
      [(0, 2 * T, 'g1'), (2 * T, 50, 'g2'), (50, 5 * T, 'g3'), (5 * T, 100, 'g4'), (100, 125, 'g5')],
      [T, 2 * T, 50, 4 * T, 5 * T, 100, 7 * T], [],
      'Producer never waits: a buffer is always free when it finishes. Two of every three refreshes show a new frame: about 40 a second.')
# 2: display pacing, same producer
strip(368, 'Display pacing, same producer', ['one frame in flight: next frame starts once last one was shown'], 125,
      {'buffer A': [(0, 2 * T, 'p', 'g1'), (2 * T, 2 * T + 24, 'w', 'g3'), (2 * T + 24, 4 * T, 'g', 'g3'), (4 * T, 100, 'p', 'g3'), (100, 124, 'w', 'g5')],
       'buffer B': [(0, 24, 'w', 'g2'), (24, 2 * T, 'g', 'g2'), (2 * T, 4 * T, 'p', 'g2'), (4 * T, 4 * T + 24, 'w', 'g4'), (4 * T + 24, 100, 'g', 'g4'), (100, 125, 'p', 'g4')],
       'buffer C': []},
      [(0, 2 * T, 'g1'), (2 * T, 4 * T, 'g2'), (4 * T, 100, 'g3'), (100, 125, 'g4')],
      [T, 2 * T, 50, 4 * T, 5 * T, 100, 7 * T], [(24, 2 * T), (2 * T + 24, 4 * T), (4 * T + 24, 100)],
      'Producer waits (red) for each frame to be shown. One new frame every second refresh: 30 a second. Shortest time from input to screen.')
# 3: inventory, fast producer
strip(624, 'Inventory, fast producer', ['5 ms per frame, 60 Hz display', 'three buffers: at most two ahead'], 50,
      {'buffer A': [(0, T, 'p', 'g1'), (T, T + 5, 'w', 'g4'), (T + 5, 2 * T, 'g', 'g4'), (2 * T, 2 * T + 5, 'w', 'g6'), (2 * T + 5, 50, 'g', 'g6')],
       'buffer B': [(0, 5, 'w', 'g2'), (5, T, 'g', 'g2'), (T + 5, T + 10, 'w', 'g5'), (T + 10, 2 * T, 'g', 'g5'), (2 * T, 50, 'p', 'g5')],
       'buffer C': [(5, 10, 'w', 'g3'), (10, T, 'g', 'g3'), (T, 2 * T, 'p', 'g3'), (2 * T + 5, 2 * T + 10, 'w', 'g7'), (2 * T + 10, 50, 'g', 'g7')]},
      [(0, T, 'g1'), (T, 2 * T, 'g3'), (2 * T, 50, 'g5')],
      [T, 2 * T, 50], [(10, T), (T + 10, 2 * T), (2 * T + 10, 50)],
      'With two frames granted and one presenting, try_acquire_write returns an empty lease. A tick takes newest (g3), retires g2 unshown and g1; its wake releases producer.')
s.text(40, 892, 'At a tick, presenter takes newest granted frame and retires every other granted or presenting buffer. A frame retired unshown (g2, g4 above) is counted in skipped_frames; its damage is already in presenter\'s region.', 11.5, MUTED, 'start')
s.text(40, 912, 'Every buffer carries generation it holds: a late retirement of an older frame cannot free a newer one, and a producer taking a buffer knows how stale it is and copies only what changed since (buffer age).', 11.5, MUTED, 'start')
s.text(40, 932, 'Free buffers are a bitmask: reserving is a count-trailing-zeros, not a scan. A producer refused is never blocked: it waits on connect_presented_wake. State machine is declared in live_surface_slots.ic.toml and model-checked.', 11.5, MUTED, 'start')
s.text(40, 958, 'Measured 2026-12-01, market board, both pacings side by side: 60 and 60 frames a second at normal priority; at background priority 25 shown under display pacing, 44 under inventory.', 11.5, INK, 'start')
s.text(40, 984, 'Same design as STXlib I/O buffering: explicit ownership states, refusal as a state, grant and retire, free slots as a bitmask, work bounded by inventory and not by latency.', 11.5, MUTED, 'start')
s.text(40, 1012, 'Timelines are computed from slot rules in src/core/live_surface/slots/live_surface_slots.hpp, not captured from a run. Source: gui_forms 942c5f6bd; LIVE_INVENTORY_PACING_2026-12-01.md.', 11, MUTED, 'start')
s.out('inventory.svg', 'GUI.Forms inventory pacing mechanism')

# ---------------- diagram 8: a window with blow-outs: invalidation, regions, aggregation
s = Svg(1430, 1000)
RED, ORG, GRE, MAG, BLU = '#cf222e', '#bc4c00', '#1a7f37', '#bf3989', '#0969da'
s.text(40, 40, 'GUI.Forms: what one window repaints, and why', 20, INK, 'start', '600')
s.text(40, 62, 'One window, six changes. Each blow-out says what was marked, what region came of it, and what ran. Outline styles are those of GUI.Forms invalidation overlay.', 12.5, MUTED, 'start')
def hl(x, y, w, h, col, dash=None, sw=2.2):
    d = f' stroke-dasharray="{dash}"' if dash else ''
    s.items.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="none" stroke="{col}" stroke-width="{sw}"{d}/>')
def num(x, y, n, col):
    s.items.append(f'<circle cx="{x}" cy="{y}" r="10" fill="{col}"/>')
    s.text(x, y + 4, str(n), 11.5, WHITE, 'middle', '700')
def callout(x, y, n, col, title, lines, ran):
    s.rect(x, y, 350, 150, WHITE, col, 7, 1.8)
    num(x + 20, y + 22, n, col)
    s.text(x + 38, y + 27, title, 13, col, 'start', '700')
    for j, line in enumerate(lines): s.text(x + 16, y + 50 + j * 17, line, 11.3, INK, 'start')
    s.text(x + 16, y + 138, ran, 11, MUTED, 'start', '600')
def leader(pts, col):
    pp = ' '.join(f'{x},{y}' for x, y in pts)
    s.items.append(f'<polyline points="{pp}" fill="none" stroke="{col}" stroke-width="1.2"/>')
# ---- mock window
WX, WY, WW, WH = 420, 100, 590, 500
s.rect(WX, WY, WW, WH, '#fbfcfd', INK, 8, 1.6)
s.rect(WX, WY, WW, 28, '#e7ebef', INK, 8, 1.6); s.rect(WX + 1, WY + 18, WW - 2, 12, '#e7ebef', '#e7ebef', 0, 0)
s.text(WX + WW / 2, WY + 19, 'a GUI.Forms window', 11.5, MUTED)
for k in range(3): s.items.append(f'<circle cx="{WX + 16 + k * 16}" cy="{WY + 14}" r="5" fill="#c9d1d9"/>')
# toolbar
for k, name in enumerate(['New', 'Open', 'Save', 'Find', 'Run']):
    x = WX + 16 + k * 78
    s.rect(x, WY + 40, 70, 28, '#eef1f4' if k != 2 else '#dbe9ff', LINE, 5, 1.0)
    s.text(x + 35, WY + 59, name, 11.5, INK)
hl(WX + 16 + 2 * 78 - 2, WY + 38, 74, 32, RED)
# list with scroll
LX, LY, LW, LH = WX + 16, WY + 84, 160, 400
s.rect(LX, LY, LW, LH, WHITE, LINE, 4, 1.0)
for r in range(15):
    s.text(LX + 10, LY + 18 + r * 26, f'row {r + 7}', 11, INK if r < 14 else GRE, 'start')
    if r: s.line([(LX, LY + r * 26), (LX + LW, LY + r * 26)], '#e7ebef', 0.8, None, False)
s.items.append(f'<rect x="{LX + 2}" y="{LY + 2}" width="{LW - 4}" height="{14 * 26 - 4}" fill="none" stroke="{GRE}" stroke-width="2" stroke-dasharray="12 5"/>')
s.rect(LX + 2, LY + 14 * 26, LW - 4, LH - 14 * 26 - 2, '#e6f4ea', GRE, 0, 2.0)
s.line([(LX + LW - 16, LY + 120), (LX + LW - 16, LY + 70)], GRE, 1.8)
# right area
RX = WX + 192
s.rect(RX, WY + 86, 150, 22, '#fff4e5', ORG, 0, 1.6, '5 3'); s.text(RX + 6, WY + 101, 'Status: ready', 11, MUTED, 'start')
s.rect(RX, WY + 114, 236, 22, '#fff4e5', ORG, 0, 1.6, '5 3'); s.text(RX + 6, WY + 129, 'Status: indexing 1,204 files', 11, INK, 'start')
s.rect(RX, WY + 150, 380, 30, WHITE, LINE, 4, 1.0); s.text(RX + 8, WY + 170, 'typed text', 11.5, INK, 'start')
s.rect(RX + 70, WY + 155, 3, 20, INK, INK, 0, 0); hl(RX + 66, WY + 153, 11, 24, RED)
s.rect(RX, WY + 196, 380, 220, '#0d2a4a', INK, 4, 1.0)
s.text(RX + 12, WY + 216, 'live surface', 11, '#9fc2ee', 'start')
s.rect(RX + 2, WY + 300, 376, 46, '#17406e', '#17406e', 0, 0)
s.items.append(f'<rect x="{RX + 2}" y="{WY + 300}" width="376" height="46" fill="none" stroke="{MAG}" stroke-width="3"/>')
s.items.append(f'<rect x="{RX + 6}" y="{WY + 304}" width="368" height="38" fill="none" stroke="{MAG}" stroke-width="1"/>')
s.rect(RX + 280, WY + 284, 84, 30, '#f6f8fa', INK, 6, 1.2); s.text(RX + 322, WY + 297, 'overlay', 11, INK)
hl(RX + 280, WY + 300, 84, 14, RED, None, 1.8)
s.rect(RX, WY + 434, 130, 26, WHITE, LINE, 4, 1.0); s.text(RX + 10, WY + 451, 'Progress: 42%', 11.5, INK, 'start')
s.items.append(f'<rect x="{RX - 2}" y="{WY + 432}" width="134" height="30" fill="none" stroke="{LINE}" stroke-width="1.4" stroke-dasharray="2 3"/>')
# ---- callouts
callout(40, 100, 1, RED, 'Hover on a button', ['Marked: a state mark (no layout, no style).', 'Settle decides once from final state.', 'Region: union of old and new picture extents,', 'that button only.'], 'Ran: one description, or none if this state was kept')
callout(40, 270, 3, GRE, 'List scrolls by one row', ['Marked: a scroll copy.', 'Pixels already shown are moved by copying.', 'Region: only the band that scrolling exposed.', 'Rows that moved are not described again.'], 'Ran: copy, then paint of one band')
callout(40, 440, 6, MUTED, 'A write of an equal value', ['Progress written as 42% again: no mark at all.', 'Had it marked paint with nothing visible changed:', 'new picture equals old one, region is empty,', 'nothing is painted, revision counts as presented.'], 'Ran: nothing')
callout(1040, 100, 4, ORG, 'A label grows', ['Marked: layout (measure, arrange) and paint.', 'Layout runs for what depends on it.', 'Region: place it left and place it took.', 'Siblings that did not move are untouched.'], 'Ran: layout for dirty subtree, one description')
callout(1040, 270, 2, RED, 'A caret blinks', ['Marked: invalidate(Rect), a localized mark.', 'Region: exactly that rectangle;', 'its description collects nothing more.', 'Checked builds verify nothing changed outside.'], 'Ran: one description, paint of a few pixels')
callout(1040, 440, 5, MAG, 'A live surface publishes', ['Marked: nothing in this window\'s tree.', 'Region: rows its damage covers, copied in.', 'Overlay above: damaged where change lies', 'beneath it, repainted over new frame, same tick.'], 'Ran: row copy, paint of overlay share; no description')
# leaders
leader([(390, 140), (408, 140), (408, WY + 34), (WX + 16 + 2 * 78 + 35, WY + 34), (WX + 16 + 2 * 78 + 35, WY + 38)], RED)
leader([(390, 340), (404, 340), (404, LY + 14 * 26 + 18), (LX + 2, LY + 14 * 26 + 18)], GRE)
leader([(390, 560), (404, 560), (404, WY + WH + 12), (RX + 65, WY + WH + 12), (RX + 65, WY + 462)], MUTED)
leader([(1040, 160), (RX + 236, WY + 125)], ORG)
leader([(1040, 330), (RX + 77, WY + 165)], RED)
leader([(1040, 500), (RX + 378, WY + 323)], MAG)
# ---- aggregation band
AY = 630
s.rect(40, AY, 1350, 250, BAND, LINE, 8, 1.0)
s.text(56, AY + 26, 'AGGREGATION', 12.5, INK, 'start', '700')
s.text(160, AY + 26, 'from rectangles to one host frame', 11.5, MUTED, 'start')
def mini(x, title, draw, lines):
    s.text(x, AY + 56, title, 12, INK, 'start', '700')
    draw(x, AY + 68)
    for j, line in enumerate(lines): s.text(x, AY + 168 + j * 16, line, 11, MUTED, 'start')
def m1(x, y):
    s.rect(x, y, 60, 40, WHITE, RED, 0, 1.8); s.rect(x + 60, y, 50, 40, WHITE, RED, 0, 1.8)
    s.text(x + 130, y + 25, '→', 16, INK); s.rect(x + 152, y, 110, 40, WHITE, RED, 0, 2.4)
    s.rect(x, y + 50, 60, 30, WHITE, RED, 0, 1.8); s.rect(x + 40, y + 62, 60, 26, WHITE, RED, 0, 1.8)
    s.text(x + 130, y + 76, '→', 16, INK); s.rect(x + 152, y + 50, 60, 30, WHITE, RED, 0, 1.8); s.rect(x + 192, y + 62, 60, 26, WHITE, RED, 0, 1.8)
def m2(x, y):
    import random
    random.seed(4)
    for k in range(22): s.rect(x + random.randint(0, 96), y + random.randint(0, 66), 12, 9, WHITE, RED, 0, 1.2)
    s.text(x + 130, y + 46, '→', 16, INK); s.rect(x + 152, y, 110, 78, WHITE, RED, 0, 2.4)
def m3(x, y):
    for k, (nm, col) in enumerate([('overlay plane', BLU), ('control plane', RED), ('backplane', MUTED)]):
        s.rect(x, y + k * 30, 250, 24, WHITE, col, 0, 1.6); s.text(x + 10, y + k * 30 + 16, nm, 10.8, col, 'start')
def m4(x, y):
    s.rect(x, y, 250, 86, WHITE, INK, 0, 1.2)
    s.rect(x + 12, y + 10, 60, 22, WHITE, RED, 0, 1.8); s.rect(x + 100, y + 44, 130, 30, WHITE, MAG, 0, 2.4)
    s.items.append(f'<rect x="{x + 14}" y="{y + 44}" width="70" height="30" fill="none" stroke="{GRE}" stroke-width="2" stroke-dasharray="12 5"/>')
mini(56, 'Merge rule', m1, ['Two rectangles join only when their union is', 'an exact rectangle. Overlap alone keeps both.'])
mini(390, 'Capacity', m2, ['At most 64 rectangles per region. Past that,', 'one bounding box: damage in spans, not specks.'])
mini(724, 'One region per paint plane', m3, ['backplane, control, overlay: each plane keeps', 'its own damage; taken together for a frame.'])
mini(1058, 'One host frame', m4, ['Screen region: damage, live regions, scroll clips.', 'Each rectangle painted under its own clip.'])
s.text(40, 908, 'Region is known before drawing: it comes from marks and from comparing each old picture with its new one, never from scanning pixels after a paint.', 11.5, MUTED, 'start')
s.text(40, 928, 'Rectangles are grown outward to whole device pixels, and by reach of content effects above a control. At paint, rectangles that overlap or lie within two logical units are merged.', 11.5, MUTED, 'start')
s.text(40, 948, 'Windows Forms: Invalidate adds a rectangle to an HWND update region; Windows hands OnPaint its bounding rectangle or region; a control repaints whatever it chooses inside it.', 11.5, MUTED, 'start')
s.text(40, 974, 'Source: gui_forms 942c5f6bd: docs/user/painting-and-damage.md (frame, damage regions), debugging.md (outline styles), LIVE_SURFACE_CONTROL_POINT.md.', 11, MUTED, 'start')
s.out('window-regions.svg', 'What one GUI.Forms window repaints, and why')

# ---------------- diagram 9: STXlib I/O buffering: send lanes and receive window
s = Svg(1430, 1010)
FREE, CLA, PUB, LEN_ = '#ffffff', '#cfe0ff', '#ffe2a8', '#e3d4f7'
s.text(40, 40, 'STXlib I/O buffering: send lanes and a receive window', 20, INK, 'start', '600')
s.text(40, 62, 'One stream over a pipe or socket. Any thread produces or consumes; one waiter thread touches the handle. Nobody waits on anybody: refusal is a state.', 12.5, MUTED, 'start')
# ---- send
s.rect(40, 84, 1350, 400, BAND, LINE, 8, 1.0)
s.text(56, 108, 'SEND: LANES', 12.5, INK, 'start', '700'); s.text(150, 108, '1 to 16 lanes per stream, each lane_bytes long, in one slab; order by ticket', 11.5, MUTED, 'start')
lx = 56
for name, col in [('free: bit set in gate', FREE), ('claimed: a producer encodes in place', CLA), ('published: waiter\'s, to write', PUB), ('lent: Windows, in a pending write', LEN_)]:
    s.rect(lx, 122, 18, 14, col, LINE, 2, 1.0); s.text(lx + 24, 134, name, 11.5, INK, 'start'); lx += len(name) * 6.4 + 54
# gate word
s.text(56, 172, 'gate word (64 bits, one compare-exchange decides all of it)', 12, INK, 'start', '700')
gx = 56; gy = 182
for w, lab in [(70, 'accepting'), (60, 'discard'), (54, 'sends'), (54, 'taken'), (240, 'generation (32 bits)'), (300, 'free lanes (16 bits)')]:
    s.rect(gx, gy, w, 30, WHITE, INK, 0, 1.2); s.text(gx + w / 2, gy + 20, lab, 11, INK); gx += w
# lanes
s.text(56, 244, 'lanes', 12, INK, 'start', '700')
states = [PUB, PUB, CLA, CLA, FREE, PUB, FREE, FREE, CLA, FREE, FREE, FREE, FREE, FREE, FREE, FREE]
tick = ['t7', 't7', 't9', 't9', '', 't8', '', '', 't10', '', '', '', '', '', '', '']
for k in range(16):
    x = 56 + k * 50
    s.rect(x, 254, 44, 44, states[k], LINE, 3, 1.0)
    s.text(x + 22, 272, str(k), 10.5, MUTED); s.text(x + 22, 290, tick[k], 11, INK, 'middle', '600')
s.text(56, 318, 'ticket ring (16 slots): entry = ticket and its lanes; waiter walks from send_next', 12, INK, 'start', '700')
for k in range(16):
    x = 56 + k * 50
    lab = {7: 't7: 0,1', 8: 't8: 5', 9: '', 10: ''}.get(k, '')
    s.rect(x, 328, 44, 30, '#fff8e6' if lab else WHITE, LINE, 3, 1.0)
    s.text(x + 22, 348, lab, 9.5, INK)
s.text(56 + 7 * 50 + 22, 374, '↑ send_next', 10.5, MUTED)
s.text(56 + 9 * 50, 374, 't7 and t8 are gathered now; t9 is claimed, not yet published, so t10 waits behind it', 10.5, MUTED, 'start')
# steps column
sx = 890
steps = [('claim(bytes)', 'any thread: load gate, take k lowest free bits, one compare-exchange'),
         ('ticket', 'one fetch_add: order of messages'),
         ('encode in place', 'producer writes into its lanes; never waits here'),
         ('publish(written)', 'unused lanes back at once; ring entry stored; backlog bit; wake'),
         ('gather', 'waiter: tickets in order, up to 16 segments, one writev or WSASend'),
         ('retire', 'waiter: one fetch_or returns freed lanes; if starved, raise writable')]
for k, (a, b) in enumerate(steps):
    y = 168 + k * 50
    num(sx + 10, y + 12, k + 1, ACC)
    s.text(sx + 28, y + 16, a, 12, INK, 'start', '700', True)
    s.text(sx + 28, y + 33, b, 10.8, MUTED, 'start')
s.text(56, 402, 'would_block: fewer than k lanes free. Claim marks stream starved, loads gate again, then answers;', 11.3, INK, 'start')
s.text(56, 418, 'waiter checks starved after freeing. A refusal never loses its wake.', 11.3, INK, 'start')
s.text(56, 438, 'A ticket holds at least one lane until retired, so at most 16 are outstanding and ticket mod 16 names one.', 11.3, MUTED, 'start')
s.text(56, 454, 'Head-of-line delay is bounded by a producer\'s encode time, never by a peer. Generation and accepting sit in', 11.3, MUTED, 'start')
s.text(56, 470, 'that same gate word, so a claim can never land in a closed or reused stream.', 11.3, MUTED, 'start')
# ---- receive
RY = 506
s.rect(40, RY, 1350, 250, BAND, LINE, 8, 1.0)
s.text(56, RY + 24, 'RECEIVE: A WINDOW OVER SLACK', 12.5, INK, 'start', '700'); s.text(290, RY + 24, 'two integers and a buffer; offsets are 64-bit stream byte counts', 11.5, MUTED, 'start')
bx, bw, by = 56, 800, RY + 56
s.rect(bx, by, bw, 40, WHITE, INK, 2, 1.2)
s.rect(bx + 120, by, 260, 40, LEN_, LINE, 0, 0.8); s.text(bx + 250, by + 25, 'granted, not yet retired', 11, INK)
s.rect(bx + 380, by, 150, 40, PUB, LINE, 0, 0.8); s.text(bx + 455, by + 25, 'delivered next', 11, INK)
s.rect(bx + 530, by, 90, 40, CLA, LINE, 0, 0.8); s.text(bx + 575, by + 25, 'unframed', 11, INK)
s.text(bx + 710, by + 25, 'room for reads', 11, MUTED)
for x, lab in [(bx, 'base'), (bx + 120, 'head'), (bx + 530, 'scan'), (bx + 620, 'tail'), (bx + bw, 'end')]:
    s.line([(x, by - 6), (x, by + 46)], INK, 1.2, None, False); s.text(x, by + 62, lab, 11, INK, 'middle', '700', True)
s.text(bx, by + 88, 'head: consumer\'s. tail: waiter\'s (it reads into tail..end). scan: first byte a framer has not looked at, so each byte is looked at once.', 11.3, MUTED, 'start')
s.text(bx, by + 108, 'Delivery in_place: view valid until handler returns. Delivery granted: view valid until retire(grant), exactly once, in order, from any thread.', 11.3, MUTED, 'start')
s.text(bx, by + 128, 'Compaction only when no grant is live: a consumer\'s view never moves. Slack exceeds message_limit: a message is always contiguous.', 11.3, MUTED, 'start')
s.text(bx, by + 158, 'Full window, or consumer answers Take::would_block: no read is issued, kernel buffer fills, peer slows. Resumes when a quarter of window is free, or on resume().', 11.3, INK, 'start')
rx = 890
for k, (a, b) in enumerate([('read', 'waiter: into tail..end, at most one window per pass'), ('frame', 'newline, bytes, or length_prefixed; over message_limit ends stream'), ('deliver', 'message(view) or message(view, grant)'), ('retire(grant)', 'consumer, any thread: stores grant end; waiter moves head')]):
    y = RY + 50 + k * 46
    num(rx + 10, y + 12, k + 1, GRN)
    s.text(rx + 28, y + 16, a, 12, INK, 'start', '700', True)
    s.text(rx + 28, y + 33, b, 10.8, MUTED, 'start')
# ---- correspondence
CY2 = 776
s.text(40, CY2 + 14, 'Same design as GUI.Forms inventory (live-surface buffers), which was derived from this one:', 12.5, INK, 'start', '700')
rows = [('', 'STXlib send lanes', 'GUI.Forms live-surface buffers'),
        ('ownership states', 'free, claimed, published, lent', 'free, writing, granted, presenting'),
        ('who holds', 'producer until publish; waiter until retire', 'producer until publish; window from tick until retire'),
        ('refusal as a state', 'claim answers would_block', 'try_acquire_write returns an empty lease'),
        ('free set', 'bits in gate word, lowest-first', 'bitmask, count-trailing-zeros'),
        ('order', 'ticket from one fetch_add', 'generation per buffer'),
        ('wake', 'a lane freeing raises writable', 'a buffer freeing calls presented wake'),
        ('bounded by', 'lanes, not latency', 'buffers, not display rate')]
for r, (a, b, c) in enumerate(rows):
    y = CY2 + 34 + r * 20
    w = '700' if r == 0 else '400'
    s.text(56, y, a, 11.3, MUTED, 'start', '600'); s.text(230, y, b, 11.3, INK, 'start', w); s.text(640, y, c, 11.3, INK, 'start', w)
s.text(40, 990, 'Source: stxlib ff5d61f, docs/dev/io_layer.md sections 3, 5.2, 5.3, 13; src/core/io/lane.ic.toml. Lane contents in figure are an example state, not a capture.', 11, MUTED, 'start')
s.out('stxlib-io-buffering.svg', 'STXlib I/O buffering: send lanes and a receive window')

# ---------------- diagram 10: unified surface
s = Svg(1430, 860)
s.text(40, 40, 'GUI.Forms surfaces: four producers, one route', 20, INK, 'start', '600')
s.text(40, 62, 'A surface is a rectangle of a window drawn off its UI thread and shown by copying finished frames. Lines start at whoever names. Solid: writes. Dashed: reads.', 12.5, MUTED, 'start')
band(88, 150, 'PRODUCERS', ['off a window\'s', 'UI thread'])
band(300, 110, 'LIVE SURFACE', ['one buffer pool', 'per surface;', 'names nothing'])
band(472, 150, 'WINDOW', ['UI thread;', 'never waits for', 'a producer'])
band(684, 84, 'DISPLAY', [])
start = len(s.items)
node(56, 124, 250, 92, 'raw producer', ['application code on its thread', 'writes pixels', 'no input, no theme'], ACC)
node(336, 124, 270, 92, 'sub-surface', ['GUI.Forms control tree, own thread', 'own marks, layout, paint, dispatcher', 'shows its window\'s theme'], ACC)
node(636, 124, 270, 92, 'content surface program', ['a program\'s own engine, on a thread', 'own fonts and look', 'stop token; abandoned after a grace'], ACC)
node(936, 124, 288, 92, 'hosted content', ['a program in its own process', 'frame slots over a channel', 'can be forced to end'], ACC)
node(336, 326, 610, 58, 'LiveSurface', ['2 to 8 buffers · whole frames with damage · inventory or display pacing · sized in device pixels'], PUR)
node(56, 506, 300, 90, 'host control', ['SubSurfaceHost or ContentSurface, or any', 'control drawing a live surface;', 'registered once, not described per frame'], INK)
node(420, 506, 300, 90, 'present tick', ['takes newest frame; places it; copies rows', 'what is drawn above is kept and', 'repainted over a new frame'], GRN)
node(784, 506, 440, 90, 'surface services', ['size, scale and content epoch · forwarded input', 'watchdog: stale, veil, caption (content surfaces today)', 'semantics published for assistive technology'], GRN)
node(420, 706, 300, 44, 'window raster, then screen', [], INK)
# producers write into pool
for x in (181, 471, 771, 1080):
    tx = min(max(x, 380), 900)
    path([(x, 216), (x, 270), (tx, 270), (tx, 326)], ACC)
label(640, 262, 'each publishes whole frames', ACC)
# window reads pool, writes report
path([(520, 506), (520, 384)], GRN, True); label(528, 448, 'reads newest frame', GRN, 'start')
path([(640, 506), (640, 384)], GRN); label(648, 448, 'retires older frames', GRN, 'start')
path([(356, 551), (420, 551)], INK)
path([(570, 596), (570, 706)], GRN); label(580, 656, 'copies rows', GRN, 'start')
# services to producers and back
path([(1190, 506), (1190, 216)], GRN); label(1182, 400, 'writes size, scale, epoch;', GRN, 'end'); label(1182, 416, 'forwards input', GRN, 'end')
path([(1010, 216), (1010, 506)], ACC); label(1002, 440, 'returns unhandled keys; publishes', ACC, 'end'); label(1002, 456, 'semantics, heartbeat (per kind)', ACC, 'end')
content = s.items[start:]
s.items[start:] = ['<g transform="translate(150,0)">'] + content + ['</g>']
s.text(40, 792, 'Built today: all four publish through a LiveSurface. Services differ by who is inside: foreign code gets a watchdog and abandonment; GUI.Forms\' own controls get a window\'s theme, ordered input and unhandled keys back.', 11.5, MUTED, 'start')
s.text(40, 812, 'Direction ruled 2026-12-03, not built: sub-surface folds into content surface; no nesting; tooltips are splashes on a persistent thread. Each kind keeps its own input rule and stop.', 11.5, INK, 'start')
s.text(40, 838, 'Source: gui_forms 942c5f6bd (live_surface headers, content_channel.cpp, content_surface.cpp, guide); SUB_SURFACES_STATEMENTS.md; DECISIONS.md.', 11, MUTED, 'start')
s.out('unified-surface.svg', 'GUI.Forms surfaces: four producers, one route')

# ---------------- diagram 11: generation
s = Svg(1430, 900)
s.text(40, 40, 'GUI.Forms Generation: from pictures to pixels', 20, INK, 'start', '600')
s.text(40, 62, 'No control code, no theme lookup and no layout run below first band. Lines start at whoever names. Solid: writes. Dashed: reads.', 12.5, MUTED, 'start')
band(88, 150, 'PICTURES', ['one list per control', 'per plane; written', 'at describe; kept'])
band(260, 120, 'WINDOW PLAN', ['kept; updated', 'only where a', 'picture changed'])
band(402, 120, 'FRAME', ['per host frame;', 'region known', 'beforehand'])
band(544, 150, 'KERNELS', ['stx_skia: stateless;', 'validate, then write;', 'no allocation in a blit'])
band(716, 80, 'RASTER', [])
start = len(s.items)
kx = 56
for nm, col in [('fill', GRN), ('pixels', GRN), ('coverage', GRN), ('shape', ACC), ('gradient', ACC), ('shadow', ACC), ('glyphs', ACC), ('group', MUTED), ('clip shape', MUTED), ('live', PUR)]:
    w = len(nm) * 7.2 + 26
    s.rect(kx, 118, w, 30, WHITE, col, 5, 1.6); s.text(kx + w / 2, 138, nm, 12, col if col != MUTED else INK, 'middle', '600'); kx += w + 8
s.text(56, 172, 'straight through (green): already pixels or coverage.  To generate (blue).  Scopes (grey).  Each item: box, clip, map; solid, replaces, covers.', 11.3, MUTED, 'start')
node(900, 108, 324, 70, 'keep policy', ['at write time: a shape, gradient or shadow', 'becomes coverage or pixels once, or stays'], AMB)
path([(900, 143), (760, 143)], AMB); label(830, 196, 'shadows always; rectangles and lines never; budget with eviction', AMB)
node(56, 288, 360, 64, 'items placed per plane, in drawing order', ['window device boxes; grids of cells find overlap'], INK)
node(456, 288, 230, 64, 'level', ['items of one level', 'share no pixel'], INK)
node(726, 288, 230, 64, 'hidden', ['wholly inside covers of a', 'later item, same group'], INK)
node(996, 288, 228, 64, 'order', ['kind, then colour or', 'source: alike run together'], INK)
node(56, 430, 360, 64, 'Gather', ['selects items under painted rectangles;', 'skips hidden; asks live covers each frame'], GRN)
node(456, 430, 360, 64, 'Generate', ['level by level; runs of one kind; a large', 'level on a thread pool, bands of rows'], GRN)
node(856, 430, 368, 64, 'route table', ['one kind, one route; all fifteen kinds to kernels;', 'painter only where a kernel declines, and for groups'], GRN)
node(56, 582, 270, 84, 'blitters', ['store · copy rows', 'blend pixels · blend coverage', 'unscaled, scaled, affine'], PUR)
node(346, 582, 270, 84, 'generators', ['coverage: rounded rectangle, stroke,', 'line, path · gradient · blur · glyphs', 'into scratch a caller owns'], PUR)
node(636, 582, 270, 84, 'image painter', ['every raster from pixels;', 'map fixed, tap tables built once;', 'loops decide nothing'], PUR)
node(926, 582, 298, 84, 'clip', ['rectangle, rounded rectangle, or', 'a shaped clip\'s coverage;', 'disjoint clips: threads without locks'], PUR)
node(456, 734, 360, 44, 'window raster (CPU, premultiplied BGRA8)', [], INK)
path([(236, 288), (236, 238)], INK, True); label(246, 250, 'reads pictures that changed', INK, 'start')
path([(236, 430), (236, 352)], GRN, True); label(246, 394, 'reads plan', GRN, 'start')
path([(416, 462), (456, 462)], GRN); path([(816, 462), (856, 462)], GRN, True)
path([(636, 494), (636, 582)], GRN); label(646, 534, 'calls, one run of one kind per call', GRN, 'start')
path([(636, 666), (636, 734)], PUR); label(646, 704, 'writes pixels', PUR, 'start')
content = s.items[start:]
s.items[start:] = ['<g transform="translate(150,0)">'] + content + ['</g>']
s.text(40, 826, 'Windows Forms draws inside OnPaint through GDI+. WPF renders a retained visual tree on a composition thread with a GPU. GUI.Forms describes once, keeps data, and generates on a CPU raster from that data.', 11.5, MUTED, 'start')
s.text(40, 846, 'No GPU path by design: no device, shader or swap chain in any contract, so output is identical in a remote session, a virtual machine or a headless test.', 11.5, MUTED, 'start')
s.text(40, 872, 'Source: gui_forms 942c5f6bd (paint_list, frame_plan, render/frame headers), stx 90446d5 (stx_skia headers). Kernel bodies not read.', 11, MUTED, 'start')
s.out('generation.svg', 'GUI.Forms Generation: from pictures to pixels')

# ---------------- diagram 12: decision paths as a hypergraph
s = Svg(1430, 960)
s.text(40, 40, 'GUI.Forms: what decides that a control resolves, lays out, describes, presents, or does nothing', 20, INK, 'start', '600')
s.text(40, 62, 'Each dot is one rule. Every fact joined to it by a solid line must hold; by a dashed line, must not hold. Facts are bits and comparisons read at settle and at describe. None is decided at a write.', 12.5, MUTED, 'start')
facts = ['mark has style: what its parts are made of changed', 'mark has measure or arrange', 'mark has paint', 'state mark only: hover, focus, focus cue, enablement',
         'its type follows GUI.Forms states', 'these states were described before (remembered)', 'current specification was written under these states',
         'control is shown: not hidden, in view', 'committed size changed at arrange', 'localized mark: invalidate(Rect)', 'an engine input or a transition step changed',
         'new picture draws same as old one']
outs = [('resolve', 'kept resolutions cleared; style place made current', AMB), ('layout', 'measure and arrange what is dirty', ACC), ('describe', 'paint routine runs once; picture kept', ACC),
        ('present only', 'picture recorded again; no routine', GRN), ('deferred', 'debt kept until shown', MUTED), ('region: that rectangle', 'nothing more is collected', RED),
        ('region: old and new extents', 'grown by effect reach', RED), ('nothing', 'no routine, no region, no paint', INK)]
FX, FW, OX, OW = 40, 430, 1010, 380
fy = lambda i: 104 + i * 62
oy = lambda i: 118 + i * 92
for i, f in enumerate(facts):
    s.rect(FX, fy(i), FW, 40, WHITE, LINE, 6, 1.2); s.text(FX + 14, fy(i) + 25, f, 12, INK, 'start')
for i, (name, sub, col) in enumerate(outs):
    s.rect(OX, oy(i), OW, 54, WHITE, col if col != MUTED else LINE, 7, 2.0)
    s.text(OX + 16, oy(i) + 23, name, 13.5, col if col != MUTED else INK, 'start', '700'); s.text(OX + 16, oy(i) + 42, sub, 11, MUTED, 'start')
rules = [  # (facts that hold, facts that must not hold, outcome index)
    ([0], [], 0), ([1], [], 1), ([2, 7], [], 2), ([2], [7], 4), ([8, 7], [], 2),
    ([3, 4, 6], [], 7), ([3, 4, 5], [6], 3), ([3, 4], [5], 2), ([3], [4], 2),
    ([10, 7], [], 3), ([9], [], 5), ([11], [], 7), ([], [11], 6)]
def curve(x1, y1, x2, y2, col, dash=False):
    d = ' stroke-dasharray="6 4"' if dash else ''
    mx = (x1 + x2) / 2
    s.items.append(f'<path d="M{x1:.0f},{y1:.0f} C{mx:.0f},{y1:.0f} {mx:.0f},{y2:.0f} {x2:.0f},{y2:.0f}" fill="none" stroke="{col}" stroke-width="1.5" opacity="0.85"{d}/>')
JX0 = 640
for k, (yes, no, o) in enumerate(rules):
    col = outs[o][2] if outs[o][2] != MUTED else '#57606a'
    ys = [fy(i) + 20 for i in yes + no]
    jy = (sum(ys) / len(ys) * 0.6 + (oy(o) + 27) * 0.4)
    jx = JX0 + (k % 5) * 62
    jy += ((k % 3) - 1) * 16
    for i in yes: curve(FX + FW, fy(i) + 20, jx, jy, col)
    for i in no: curve(FX + FW, fy(i) + 20, jx, jy, col, True)
    curve(jx, jy, OX, oy(o) + 27, col)
    s.items.append(f'<circle cx="{jx:.0f}" cy="{jy:.0f}" r="6" fill="{col}"/>')
s.text(40, 868, 'Reading it: a paint mark on a shown control describes it; on a hidden one its debt waits. A state mark on a type that follows GUI.Forms states costs nothing if nothing changed since its', 11.5, MUTED, 'start')
s.text(40, 886, 'specification was written, a re-recording if those states were seen before, one description otherwise. Whatever ran, an equal picture collects no region and paints nothing.', 11.5, MUTED, 'start')
s.text(40, 910, 'Windows Forms has two inputs to this decision and both are imperative: Invalidate (a rectangle) and a layout request. What changed, and whether anything visible changed, is not known to it.', 11.5, MUTED, 'start')
s.text(40, 936, 'Source: gui_forms 942c5f6bd: settle_touch, settle_states, run_describe_engine, run_present_engine, collect rules in docs/user/painting-and-damage.md "The frame".', 11, MUTED, 'start')
s.out('decision-paths.svg', 'What decides that a control resolves, lays out, describes, presents or does nothing')

# ---------------- diagram 13: control flow, cut by lane (processes, wires, ports)
s = Svg(1750, 1330)
DX = 150
PC = {'α': ('#9a6700', '#fff8e6'), 'β': ('#8250df', '#f6f0ff'), 'γ': ('#1a7f37', '#eafaee'), 'δ': ('#bf3989', '#ffeff7'),
      'ε': ('#cf222e', '#ffeeee'), 'ζ': ('#1b7c83', '#e8f8f9'), 'η': ('#bc4c00', '#fff1e5')}
class El:
    def __init__(self, x, yc, w, h): self.x, self.yc, self.w, self.h = x + DX, yc, w, h
    def l(self, dy=0): return (self.x, self.yc + dy)
    def r(self, dy=0): return (self.x + self.w, self.yc + dy)
def cf_sub(cx, y, lines):
    for i, t_ in enumerate(lines): s.text(cx, y + i * 13, t_, 10.6, MUTED)
def cf_lane(y, h, title, lines):
    s.rect(DX + 40, y, 1540, h, '#fbfcfe', ACC, 8, 1.3, '3 4')
    s.text(24, y + 24, title, 14.5, INK, 'start', '700')
    for i, t_ in enumerate(lines): s.text(24, y + 44 + i * 15, t_, 11.2, MUTED, 'start')
def cf_proc(x, yc, w, name, sub=(), tag=None, h=40, mono=True):
    e = El(x, yc, w, h)
    s.rect(e.x, yc - h / 2, w, h, WHITE, INK, 3, 1.5)
    s.text(e.x + w / 2, yc + 4.5, name, 12.3, INK, 'middle', '600', mono)
    if tag: s.text(e.x + w / 2, yc - h / 2 - 6, tag, 10.4, MUTED)
    cf_sub(e.x + w / 2, yc + h / 2 + 14, sub)
    return e
def cf_wire(x, yc, w, name, sub=(), ext=False):
    e = El(x, yc, w, 26)
    s.rect(e.x, yc - 13, w, 26, BAND if ext else '#eef4ff', MUTED if ext else ACC, 5, 1.4, '5 3' if ext else None)
    s.text(e.x + w / 2, yc + 4.3, name, 12, INK if ext else '#0a3069', 'middle', '600')
    cf_sub(e.x + w / 2, yc + 27, sub)
    return e
def cf_port(x, yc, w, key, name, sub=()):
    e = El(x, yc, w, 28); col, tint = PC[key]; X = e.x
    pts = f'{X},{yc - 14} {X + w - 12},{yc - 14} {X + w},{yc} {X + w - 12},{yc + 14} {X},{yc + 14}'
    s.items.append(f'<polygon points="{pts}" fill="{tint}" stroke="{col}" stroke-width="1.7" stroke-linejoin="round"/>')
    s.text(X + (w - 8) / 2, yc + 4.5, f'{key}  {name}', 12.2, col, 'middle', '700')
    cf_sub(X + (w - 8) / 2, yc + 28, sub)
    return e
def cf_conn(a, b):
    (x1, y1), (x2, y2) = a, b; mx = (x1 + x2) / 2
    s.items.append(f'<path d="M{x1:.0f},{y1:.0f} C{mx:.0f},{y1:.0f} {mx:.0f},{y2:.0f} {x2:.0f},{y2:.0f}" fill="none" stroke="{INK}" stroke-width="1.4"/>')
    for x, y in (a, b): s.items.append(f'<circle cx="{x:.0f}" cy="{y:.0f}" r="3" fill="{INK}"/>')
def cf_rpath(pts, col=INK, dash=None, sw=1.4, dots=True, r=9):
    pts = [(x + DX, y) for x, y in pts]
    d = f'M{pts[0][0]:.0f},{pts[0][1]:.0f}'
    for i in range(1, len(pts) - 1):
        (x0, y0), (x1, y1), (x2, y2) = pts[i - 1], pts[i], pts[i + 1]
        def toward(ax, ay, bx, by):
            L = max(1e-6, ((bx - ax) ** 2 + (by - ay) ** 2) ** 0.5); k = min(r, L / 2) / L
            return ax + (bx - ax) * k, ay + (by - ay) * k
        ax, ay = toward(x1, y1, x0, y0); bx, by = toward(x1, y1, x2, y2)
        d += f' L{ax:.0f},{ay:.0f} Q{x1:.0f},{y1:.0f} {bx:.0f},{by:.0f}'
    d += f' L{pts[-1][0]:.0f},{pts[-1][1]:.0f}'
    da = f' stroke-dasharray="{dash}"' if dash else ''
    s.items.append(f'<path d="{d}" fill="none" stroke="{col}" stroke-width="{sw}"{da}/>')
    if dots:
        for x, y in (pts[0], pts[-1]): s.items.append(f'<circle cx="{x:.0f}" cy="{y:.0f}" r="3" fill="{col}"/>')
def cf_cut(key, pts): cf_rpath(pts, PC[key][0], '5 4', 1.6, False)

s.text(24, 38, 'GUI.Forms control flow, cut by lane', 20, INK, 'start', '600')
s.text(24, 60, 'A box is a process. A blue node is a wire: a named thing one process hands another. A wire that leaves its lane is cut into a pair of ports with one name; a dashed line joins each pair. Left to right inside a lane.', 12.5, MUTED, 'start')

# ---- lane 1: per entry
cf_lane(96, 270, 'Per entry', ['Interaction, with Evaluation', 'and Acquisition on demand.', 'UI thread. No frame is', 'involved: a burst of input', 'goes round many times', 'before anything is drawn.'])
ext = cf_wire(60, 186, 120, 'native entry', ['input, posted work,', 'timer, display tick'], True)
disp = cf_proc(220, 186, 120, 'dispatch', ['one at a time,', 'to completion'], 'Interaction')
wr = cf_wire(380, 186, 90, 'write', ['value changes now'])
mk = cf_proc(510, 186, 110, 'mark_dirty', ['a typed mark only:', 'no layout, no paint'], 'Interaction')
pa = cf_port(880, 186, 160, 'α', 'PendingTouch', ['marks, merged by OR', 'per Segment'])
q = cf_wire(380, 281, 90, 'question')
rb = cf_proc(510, 256, 110, 'read barrier', ['Evaluation, for what is dirty'], None, 28, False)
rv = cf_proc(510, 306, 110, 'resolver', ['Acquisition, for what it needs'], None, 28, False)
an1 = cf_wire(670, 256, 140, 'arranged geometry'); an2 = cf_wire(670, 306, 140, 'resolved state')
col = cf_proc(1290, 186, 110, 'collect', ['every entry ends here;', 'a frame begins nowhere else'], 'Interaction', 60, False)
gin = cf_port(1090, 256, 150, 'γ', 'region')
rd = cf_wire(1440, 150, 130, 'redraw rectangles', ['to OS, one per rectangle'], True)
wk = cf_wire(1440, 212, 130, 'wake', ['armed at next_wake()'], True)
bo = cf_port(1440, 290, 130, 'β', 'take_damage', ['opens a frame'])
cf_conn(ext.r(), disp.l(-8)); cf_conn(disp.r(-8), wr.l()); cf_conn(wr.r(), mk.l()); cf_conn(mk.r(), pa.l())
cf_conn(disp.r(8), q.l()); cf_conn(q.r(), rb.l()); cf_conn(q.r(), rv.l()); cf_conn(rb.r(), an1.l()); cf_conn(rv.r(), an2.l())
cf_rpath([(810, 256), (838, 256), (838, 346), (196, 346), (196, 194), (220, 194)])
cf_rpath([(810, 306), (838, 306)])
s.text(DX + 210, 360, 'answers return to their handler: this loop runs inside one entry', 10.6, MUTED, 'start')
cf_rpath([(280, 166), (280, 124), (1262, 124), (1262, 170), (1290, 170)])
s.text(DX + 760, 118, 'entry ends', 10.6, MUTED)
cf_conn(gin.r(), col.l(14)); cf_conn(col.r(-16), rd.l()); cf_conn(col.r(0), wk.l()); cf_conn(col.r(16), bo.l())

# ---- lane 2: frame preparation
cf_lane(420, 216, 'Frame preparation', ['Evaluation, Acquisition,', 'Production.', 'FrameSequence::prepare_frame(),', 'made by Window per call,', 'at take_damage and again at', 'draw. Bits drive every step:', 'cost follows what changed,', 'not tree size.'])
a2 = cf_port(60, 496, 150, 'α', 'PendingTouch'); b2 = cf_port(60, 566, 150, 'β', 'take_damage')
st = cf_proc(250, 531, 100, 'settle', ['marks become', 'owed work'], 'Evaluation')
fb = cf_wire(390, 531, 100, 'FrameBit', ['resolve_owed,', 'describe_owed,', 'present_owed'])
rs = cf_proc(530, 496, 100, 'resolve', [], 'Acquisition', 30); ly = cf_proc(530, 566, 100, 'layout', ['measure, arrange'], 'Evaluation', 30)
wrs = cf_wire(670, 496, 120, 'resolved state'); wge = cf_wire(670, 566, 120, 'geometry')
ds = cf_proc(830, 531, 100, 'describe', ['paint routine,', 'once per owed'], 'Production')
sp = cf_wire(970, 531, 110, 'specification', ['parts, covers,', 'commands'])
pr = cf_proc(1120, 531, 90, 'present', ['no routine runs'], 'Production')
pc = cf_wire(1250, 531, 90, 'picture', ['paint list per', 'control, plane'])
pl = cf_proc(1370, 531, 56, 'plan', [], 'Production')
g2 = cf_port(1450, 492, 122, 'γ', 'region', ['old picture against new'])
d2 = cf_port(1450, 572, 122, 'δ', 'window plan')
cf_conn(a2.r(), st.l(-8)); cf_conn(b2.r(), st.l(8)); cf_conn(st.r(), fb.l()); cf_conn(fb.r(), rs.l()); cf_conn(fb.r(), ly.l())
cf_conn(rs.r(), wrs.l()); cf_conn(ly.r(), wge.l()); cf_conn(wrs.r(), ds.l(-8)); cf_conn(wge.r(), ds.l(8))
cf_conn(ds.r(), sp.l()); cf_conn(sp.r(), pr.l()); cf_conn(pr.r(), pc.l()); cf_conn(pc.r(), pl.l()); cf_conn(pl.r(-8), g2.l()); cf_conn(pl.r(8), d2.l())

# ---- lane 3: draw
cf_lane(690, 150, 'Draw', ['Generation.', 'No control code, no theme', 'lookup, no layout.'])
d3 = cf_port(240, 736, 150, 'δ', 'window plan')
dr = cf_wire(60, 790, 120, 'draw request', ['OS, for rectangles', 'collect asked for'], True)
ga = cf_proc(430, 765, 100, 'gather', ['plan items under rectangles;', 'hidden ones skipped'], 'Generation', 40, False)
fbt = cf_wire(600, 765, 110, 'frame batch', ['runs by level, kind'])
gn = cf_proc(780, 765, 100, 'generate', ['stx_skia kernels;', 'levels on a thread pool'], 'Generation', 40, False)
e3 = cf_port(950, 765, 160, 'ε', 'window raster', ['region drawn'])
cf_conn(d3.r(), ga.l(-8)); cf_conn(dr.r(), ga.l(8)); cf_conn(ga.r(), fbt.l()); cf_conn(fbt.r(), gn.l()); cf_conn(gn.r(), e3.l())
s.text(DX + 1180, 752, 'Preparation runs again before gather: OS schedules', 11, MUTED, 'start')
s.text(DX + 1180, 768, 'draw, and marks can arrive between.', 11, MUTED, 'start')
s.text(DX + 1180, 790, 'Items of one level share no pixel, so a level is', 11, MUTED, 'start')
s.text(DX + 1180, 806, 'drawn by several threads without locks.', 11, MUTED, 'start')

# ---- lane 4: emission
cf_lane(894, 196, 'Emission', ['Managed by a host.', 'GUI.Forms output goes', 'out opaque.'])
e4 = cf_port(950, 950, 160, 'ε', 'window raster')
z4 = cf_port(300, 1010, 130, 'ζ', 'frame')
plf = cf_proc(480, 1010, 140, 'place live frames', ['copy damaged rows; repaint', 'what is drawn above'], 'Emission', 40, False)
h4 = cf_port(700, 1042, 150, 'η', 'presented', ['generation shown,', 'display timing'])
hand = cf_proc(1180, 965, 100, 'hand to OS', [], 'Emission', 40, False)
scr = cf_wire(1340, 936, 120, 'pixels on screen', [], True)
rc = cf_wire(1340, 1000, 120, 'PaintReceipt', ['rendered revision becomes', 'presented only by it'], True)
cf_conn(z4.r(), plf.l()); cf_conn(plf.r(-8), hand.l(8)); cf_conn(plf.r(8), h4.l()); cf_conn(e4.r(), hand.l(-8)); cf_conn(hand.r(-8), scr.l()); cf_conn(hand.r(8), rc.l())

# ---- lane 5: producer
cf_lane(1134, 110, 'Producer', ['Its own thread and clock.', 'A stalled UI thread never', 'stops it.'])
h5 = cf_port(60, 1184, 130, 'η', 'presented')
pcr = cf_proc(230, 1184, 130, 'LiveSurfacePacer', ['inventory or display pacing'])
ms = cf_wire(400, 1184, 90, 'may start')
aq = cf_proc(530, 1184, 140, 'try_acquire_write', ['never blocks'])
ls = cf_wire(710, 1184, 90, 'write lease')
pb = cf_proc(840, 1184, 120, 'publish(damage)', ['a whole frame'])
z5 = cf_port(1000, 1184, 110, 'ζ', 'frame')
cf_conn(h5.r(), pcr.l()); cf_conn(pcr.r(), ms.l()); cf_conn(ms.r(), aq.l()); cf_conn(aq.r(), ls.l()); cf_conn(ls.r(), pb.l()); cf_conn(pb.r(), z5.l())

# ---- cuts: one dashed line per port pair
cf_cut('α', [(888, 200), (888, 384), (135, 384), (135, 482)])
cf_cut('β', [(1452, 304), (1452, 406), (48, 406), (48, 566), (60, 566)])
cf_cut('γ', [(1512, 478), (1512, 395), (1102, 395), (1102, 270)])
cf_cut('δ', [(1462, 586), (1462, 662), (252, 662), (252, 722)])
cf_cut('ε', [(962, 779), (962, 936)])
cf_cut('η', [(712, 1056), (712, 1118), (125, 1118), (125, 1170)])
cf_cut('ζ', [(1055, 1170), (1055, 1106), (312, 1106), (312, 1024)])

s.text(24, 1276, 'Reading it: a write crosses to a frame only as marks (α). Production starts only when an entry ends in collect (β), and what comes back is a region (γ). Draw starts only when OS asks, reads a plan (δ) and', 11.5, MUTED, 'start')
s.text(24, 1294, 'runs no control code. A producer meets a window at two ports only: a published frame (ζ) and a report of what was shown (η). Grey dashed nodes are OS: redraw rectangles leave lane 1 and return as a draw request.', 11.5, MUTED, 'start')
s.text(24, 1316, 'Source: gui_forms 942c5f6bd (collect, take_damage, prepare_frame, draw request, live-surface presentation). Form after cut hypergraphs of string diagrams.', 11, MUTED, 'start')
s.out('control-flow.svg', 'GUI.Forms control flow as lanes of processes, wires and ports')

# ---------------- diagram 14: who names whom, with the exceptions traced
import json as _json
_m = _json.loads((OUT / 'layer_matrix.json').read_text())
_a, _b = _m['after'], _m['before']
AREAS = _a['areas']
s = Svg(1500, 840)
s.text(40, 40, 'Who names whom in GUI.Forms core', 20, INK, 'start', '600')
s.text(40, 62, 'A row names its columns. Areas stand in the layer manifest\'s order, lowest first, so the rule is a lower triangle: an area names only areas before it.', 12.5, MUTED, 'start')
s.text(40, 80, 'A number is how many distinct names. Above the diagonal nothing may stand unless the manifest names it as an exception, or holds it at a count that may not rise.', 12.5, MUTED, 'start')
CW, CH, MX, MY = 70, 44, 150, 150
short = lambda a: a.split('/')[-1]
EXC, HELD = '#9a6700', '#cf222e'
for j, a in enumerate(AREAS):
    s.text(MX + j * CW + CW / 2, MY - 12, short(a), 10.3, INK if j < 9 else MUTED, 'middle', '600')
    s.text(MX - 10, MY + j * CH + CH / 2 + 4, short(a), 11.5, INK if j < 9 else MUTED, 'end', '600')
s.text(MX + 4.5 * CW, MY - 34, 'is named', 11.5, MUTED)
s.text(40, MY + 5.5 * CH, 'names', 11.5, MUTED, 'start')
cell_at = {}
for i, src in enumerate(AREAS):
    for j, dst in enumerate(AREAS):
        x, y = MX + j * CW, MY + i * CH
        c = _a['cells'].get(f'{src} -> {dst}')
        if i == j:
            s.rect(x, y, CW, CH, '#d0d7de', '#d0d7de', 0, 1)
            continue
        if j < i:
            n = c['names'] if c else 0
            shade = '#ffffff' if not n else ['#eef4ff', '#dbe8ff', '#c2d8ff', '#a6c5ff'][min(3, len(str(n)) - 1 + (1 if n >= 30 else 0))]
            s.rect(x, y, CW, CH, shade, '#d0d7de', 0, 1)
            if n: s.text(x + CW / 2, y + CH / 2 + 4.5, str(n), 12.5, '#0a3069')
            continue
        exempt = c.get('exempt', []) if c else []
        held = (len(c.get('upward_names', [])) + c.get('upward_includes', 0)) if c else 0
        if not c or not (exempt or held):
            s.rect(x, y, CW, CH, '#fbfcfd', '#e6eaef', 0, 1)
            continue
        col = HELD if held and not exempt else EXC
        s.rect(x + 1.5, y + 1.5, CW - 3, CH - 3, '#fff8e6' if exempt else '#ffeeee', col, 3, 2)
        label = ' + '.join(([str(len(exempt))] if exempt else []) + ([str(held)] if held else []))
        s.text(x + CW / 2, y + CH / 2 + 4.5, label, 12.5, col, 'middle', '700')
        cell_at[(short(src), short(dst))] = (x + CW - 2, y + CH - 5, x + CW / 2, y)
# diagonal guide
s.items.append(f'<path d="M{MX},{MY} L{MX + 11 * CW},{MY + 11 * CH}" stroke="#8c959f" stroke-width="1" stroke-dasharray="4 4" fill="none"/>')
s.text(MX + 1.0 * CW, MY + 2.5 * CH + 4, 'allowed', 12, '#0a3069', 'middle', '600')
s.text(MX + 2.2 * CW, MY + 0.55 * CH, 'must stay empty', 12, MUTED, 'start', '600')
# ---- the overlay: each exception traced from its cells to why it is needed
CX, CW2 = 985, 480
notes = [
    ('E7', EXC, [('theme', 'control'), ('theme', 'window')], 'theme names Control and Window',
     ['Theme\'s public declarations take a control or a window (part painting, the canvas look,',
      'a window\'s backdrop). They are declared in theme and defined in control and resolver;',
      'callers call them there. The theme area itself reads no control.']),
    ('E1', EXC, [('control', 'surface_root')], 'control names SurfaceRoot and its access types',
     ['A control tree and its root are mutual by design: a control reaches its root to mark,',
      'to take capture and focus. The list of names is frozen; three includes are held at baseline.']),
    ('E2', EXC, [('control', 'window'), ('surface_root', 'window')], 'control and surface_root name Window',
     ['A control\'s window() and the root\'s link back to the window presenting it.',
      'It observes and never owns.']),
    ('E3', EXC, [('surface_root', 'controls')], 'surface_root names RuleSet',
     ['A designed seam: core holds a window\'s rule set and never names its members.']),
    ('held', HELD, [('control', 'controls'), ('surface_root', 'controls')], 'held at their count; none may rise',
     ['control: ContainerControl, ErrorProvider, HelpProvider.',
      'surface_root: CaretBlinkSchedule, NotifyIcon, RibbonToolTip, ToolTip.',
      'Each is a control type core still names. They are debts, not designs.']),
]
ny = 150
for tag, col, cells, head, lines in notes:
    h = 46 + len(lines) * 16
    s.rect(CX, ny, CW2, h, WHITE, col, 6, 1.6)
    s.rect(CX + 10, ny + 10, 44, 20, col, col, 4, 1)
    s.text(CX + 32, ny + 24.5, tag, 11.5, WHITE, 'middle', '700')
    s.text(CX + 64, ny + 25, head, 12.8, INK, 'start', '600')
    for k, line in enumerate(lines):
        s.text(CX + 14, ny + 48 + k * 16, line, 11.3, MUTED, 'start')
    for n, key in enumerate(cells):
        if key not in cell_at: continue
        x1, y1, xt, yt = cell_at[key]
        y1 -= [n_[0] for n_ in notes].index(tag) * 3
        ty = ny + 20 + n * 12
        bend = CX - 26 - notes.index((tag, col, cells, head, lines)) * 9
        s.items.append(f'<path d="M{x1:.0f},{y1:.0f} L{bend - 8:.0f},{y1:.0f} Q{bend:.0f},{y1:.0f} {bend:.0f},{y1 + (8 if ty > y1 else -8):.0f} L{bend:.0f},{ty + (-8 if ty > y1 else 8):.0f} Q{bend:.0f},{ty:.0f} {bend + 8:.0f},{ty:.0f} L{CX:.0f},{ty:.0f}" fill="none" stroke="{col}" stroke-width="1.5" opacity="0.9"/>')
        s.items.append(f'<circle cx="{x1:.0f}" cy="{y1:.0f}" r="3.2" fill="{col}"/>')
    ny += h + 14
# ---- what the cleanup changed
by = MY + 11 * CH + 40
s.text(40, by, 'What the cleanup changed (3e79bb1dd to 4e3ce934a)', 13.5, INK, 'start', '600')
def n_of(d, a, b): return d['cells'].get(f'core/{a} -> core/{b}', {}).get('names', 0)
changes = [
    'display no longer includes anything of control: the one cell above the diagonal that no exception covered is gone.',
    f'The frame sequence moved onto Window: window names {n_of(_a, "window", "surface_root")} of surface_root\'s names (was {n_of(_b, "window", "surface_root")}) and {n_of(_a, "window", "display")} of display\'s (was {n_of(_b, "window", "display")}).',
    f'Theme rules were split, values to theme and compiling to engine: control names {n_of(_a, "control", "theme")} of theme\'s names (was {n_of(_b, "control", "theme")}); resolver names {n_of(_a, "resolver", "theme")} (was {n_of(_b, "resolver", "theme")}).',
    'Not in this matrix: core areas outside the nine are not ranked against each other; two of them name ContentSurface and ErrorProvider in controls, held at baseline.',
]
for k, line in enumerate(changes):
    s.text(40, by + 24 + k * 19, line, 11.8, MUTED, 'start')
s.text(40, by + 24 + len(changes) * 19 + 14, 'Source: tools/check_layers.py and manifests/layers.toml on branch claude/layer-order at 4e3ce934a, which is not in a checkpoint yet. Exception text is the manifest\'s, shortened.', 11, MUTED, 'start')
s.out('layer-matrix.svg', 'Who names whom among GUI.Forms core areas, with each exception traced to its reason')
print('written')

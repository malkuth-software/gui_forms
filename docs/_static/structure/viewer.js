/* GUI.Forms structure viewer.
 *
 * Copied by tools/structure_viewer/structure_viewer.py beside its two data
 * files, structure-summary.js and structure-symbols.js, which it loads from
 * the folder this script came from; it makes no other request, except for
 * source text when the mount element names a code folder (data-code-base).
 * Mounts into the element with the id sv-app; all CSS is scoped under it.
 *
 * Bands are layers, lowest first; a card is an area (in controls and in
 * core's unranked row, a family of areas) and shows the graph inside it.
 * The summary draws the first view; the symbols file, loaded next, holds
 * the whole graph, and opening, searching and the side panel's lists wait
 * for it. The layout is computed here, for what is open: what is mostly
 * named goes up, what mostly names goes down.
 */
(function () {
  'use strict';
  const root = document.getElementById('sv-app');
  if (!root) return;
  const script = document.currentScript;
  const BASE = script && script.src ? script.src.slice(0, script.src.lastIndexOf('/') + 1) : '';
  const CODE_BASE = root.getAttribute('data-code-base');

  const CSS = `
#sv-app { --ink:#1f2328; --muted:#5b6672; --line:#d5dbe1; --soft:#f5f7f9; --acc:#0b57d0; --warn:#b54708;
  display:grid; grid-template-rows:auto auto 1fr; grid-template-columns:1fr minmax(280px, 34%);
  height:var(--sv-height, 82vh); min-height:480px; border:1px solid var(--line); border-radius:8px; overflow:hidden;
  font:13px -apple-system, 'Segoe UI', Helvetica, Arial, sans-serif; color:var(--ink); background:#fff; text-align:left; }
#sv-app * { box-sizing:border-box; }
#sv-bar, #sv-chips { grid-column:1 / 3; display:flex; gap:10px; align-items:center; padding:8px 14px; flex-wrap:wrap; }
#sv-bar { border-bottom:1px solid #eceff2; }
#sv-chips { padding:6px 14px; border-bottom:1px solid var(--line); gap:6px; }
#sv-bar .sv-title { font-size:15px; margin:0 4px 0 0; font-weight:700; }
#sv-app .pill { font-size:11.5px; font-weight:600; padding:3px 10px; border-radius:999px; border:1px solid #9db8e8; background:#e8f0fe; color:#0b3d91; white-space:nowrap; }
#sv-app .stat { display:flex; flex-direction:column; line-height:1.1; margin:0 4px; }
#sv-app .stat b { font-size:14px; } #sv-app .stat span { font-size:10.5px; color:var(--muted); }
#sv-bar button, #sv-side button { font:inherit; font-size:12px; padding:4px 10px; border:1px solid var(--line); border-radius:6px; background:#fff; color:var(--ink); cursor:pointer; }
#sv-bar button:hover { border-color:#8c959f; } #sv-bar button.on { background:#e8f0fe; border-color:#9db8e8; color:#0b3d91; font-weight:600; }
#sv-find { position:relative; }
#sv-q { font:inherit; width:250px; max-width:60vw; padding:5px 10px; border:1px solid var(--line); border-radius:6px; background:#fff; color:var(--ink); }
#sv-hits { position:absolute; top:32px; left:0; width:520px; max-width:90vw; max-height:420px; overflow:auto; background:#fff; border:1px solid var(--line); border-radius:8px; box-shadow:0 8px 24px rgba(31,35,40,.15); z-index:5; display:none; }
#sv-hits div { padding:5px 10px; cursor:pointer; white-space:nowrap; overflow:hidden; text-overflow:ellipsis; }
#sv-hits div:hover { background:var(--soft); }
#sv-hits .k { color:var(--muted); font-size:11px; display:inline-block; width:76px; }
#sv-app .chip { font:600 11px ui-monospace, 'SF Mono', Consolas, monospace; padding:3px 8px; border-radius:6px; border:1px solid var(--line); background:var(--soft); cursor:pointer; white-space:nowrap; }
#sv-app .chip:hover { border-color:#8c959f; } #sv-app .chip i { font-style:normal; font-weight:400; color:var(--muted); margin-left:5px; }
#sv-app .leg { font-size:11px; padding:2px 9px; border-radius:999px; border:1px solid; white-space:nowrap; background:#fff; }
#sv-stage { position:relative; overflow:hidden; background:#fff; cursor:grab; touch-action:none; }
#sv-stage.drag { cursor:grabbing; }
#sv-app svg { width:100%; height:100%; display:block; user-select:none; -webkit-user-select:none; }
#sv-side { border-left:1px solid var(--line); overflow:auto; padding:14px 16px 40px; background:#fff; }
#sv-side h2 { font-size:14px; margin:0 0 2px; word-break:break-word; border:0; padding:0; }
#sv-side .where { color:var(--muted); font-size:12px; word-break:break-all; margin-bottom:8px; }
#sv-side .crumbs { font-size:12px; color:var(--muted); margin-bottom:8px; }
#sv-side a { color:var(--acc); cursor:pointer; text-decoration:none; } #sv-side a:hover { text-decoration:underline; }
#sv-side .btns { display:flex; gap:6px; margin:8px 0; flex-wrap:wrap; }
#sv-side h3 { font-size:11.5px; color:#1a7f37; margin:16px 0 5px; font-weight:700; letter-spacing:.04em; text-transform:uppercase; }
#sv-side .row { display:flex; gap:8px; padding:5px 8px; font-size:12px; cursor:pointer; border:1px solid #e3e8ee; border-left:3px solid #9db8e8; border-radius:6px; margin-bottom:4px; background:#fbfcfd; }
#sv-side .row.w { border-left-color:#e0a15e; } #sv-side .row.g { border-left-color:#7fc79a; }
#sv-side .row:hover { background:#f0f4f8; }
#sv-side .row .n { color:var(--muted); min-width:34px; text-align:right; font-variant-numeric:tabular-nums; }
#sv-side .row .t { font-family:ui-monospace, 'SF Mono', Consolas, monospace; font-size:11.5px; word-break:break-all; }
#sv-side .row .kd { color:var(--muted); margin-left:auto; white-space:nowrap; font-size:11px; }
#sv-side .note { color:var(--muted); font-size:12px; margin:6px 0; line-height:1.45; }
#sv-side .warn { color:var(--warn); font-size:12px; margin:6px 0; }
#sv-app pre.code { font:11.5px/1.45 ui-monospace, 'SF Mono', Consolas, monospace; background:var(--soft); color:var(--ink); border:1px solid var(--line); border-radius:6px; padding:8px 0; overflow:auto; margin:6px 0; max-height:64vh; }
#sv-app pre.code span.l { display:block; padding:0 10px 0 0; white-space:pre; }
#sv-app pre.code span.l b { display:inline-block; width:46px; text-align:right; padding-right:10px; color:#8c959f; font-weight:400; user-select:none; }
#sv-app pre.code mark { background:#fff3b0; color:inherit; }
#sv-app pre.code a { color:var(--acc); text-decoration:underline dotted; cursor:pointer; }
#sv-app text { font-family:-apple-system, 'Segoe UI', Helvetica, Arial, sans-serif; }
#sv-app text.m { font-family:ui-monospace, 'SF Mono', Consolas, monospace; }
#sv-app .node { cursor:pointer; }
#sv-app .node:hover > rect.b { stroke:#0b57d0; }
#sv-app .edgehit { stroke:transparent; stroke-width:11; fill:none; cursor:pointer; }
#sv-world.far .d { display:none; } #sv-world:not(.far) .far { display:none; }
#sv-bar select { font:inherit; font-size:12px; padding:4px 8px; border:1px solid var(--line); border-radius:6px; background:#fff; color:var(--ink); }
@media (max-width: 900px) {
  #sv-app { grid-template-columns:1fr; grid-template-rows:auto auto 1fr 40%; }
  #sv-bar, #sv-chips { grid-column:1; }
  #sv-side { border-left:0; border-top:1px solid var(--line); }
}`;
  const style = document.createElement('style');
  style.textContent = CSS;
  document.head.appendChild(style);
  root.innerHTML = `
  <div id="sv-bar">
    <span class="sv-title">GUI.Forms structure</span>
    <span class="pill" id="sv-meta">loading</span>
    <span id="sv-stats" style="display:flex"></span>
    <span id="sv-find"><input id="sv-q" placeholder="Find area, class, function…" autocomplete="off" aria-label="Find a symbol"><div id="sv-hits"></div></span>
    <select id="sv-kinds" title="Which kinds of reference count"><option value="63">All kinds of reference</option><option value="1">Calls only</option><option value="2">Type uses only</option><option value="4">Plain references only</option><option value="24">Inheritance and overrides only</option></select>
    <button id="sv-zin" aria-label="Zoom in">+</button><button id="sv-zout" aria-label="Zoom out">−</button><button id="sv-fit">Fit all</button>
    <button id="sv-subs" class="on">Sub-DAGs: On</button><button id="sv-ag" class="on">Against rank: On</button><button id="sv-all">All references: Off</button><button id="sv-collapse">Reset</button>
    <span id="sv-count" style="color:#5b6672;font-size:12px"></span>
  </div>
  <div id="sv-chips"></div>
  <div id="sv-stage"><svg id="sv-svg"><defs>
    <marker id="sv-ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="9" markerHeight="9" markerUnits="userSpaceOnUse" orient="auto"><path d="M0,0 L10,5 L0,10 z" fill="context-stroke"/></marker>
    <marker id="sv-ahr" viewBox="0 0 10 10" refX="1" refY="5" markerWidth="9" markerHeight="9" markerUnits="userSpaceOnUse" orient="auto"><path d="M10,0 L0,5 L10,10 z" fill="context-stroke"/></marker>
  </defs><g id="sv-world"></g></svg></div>
  <div id="sv-side"><div class="note">Loading the structure…</div></div>`;

  const $ = id => document.getElementById('sv-' + id);
  const esc = s => String(s).replace(/[&<>"]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'}[c]));

  // ---------- decoding the data files (structure_viewer.py's container)
  function loadData(name) {
    return new Promise((resolve, reject) => {
      const have = () => self.GFStructure && self.GFStructure[name];
      if (have()) { resolve(have()); return; }
      const tag = document.createElement('script');
      tag.src = BASE + 'structure-' + name + '.js';
      tag.onload = () => have() ? resolve(have()) : reject(new Error(name + ' data is empty'));
      tag.onerror = () => reject(new Error('cannot load structure-' + name + '.js'));
      document.head.appendChild(tag);
    });
  }
  async function decode(base64) {
    if (typeof DecompressionStream === 'undefined') throw new Error('this browser cannot decompress the data (DecompressionStream)');
    const packed = Uint8Array.from(atob(base64), c => c.charCodeAt(0));
    const stream = new Blob([packed]).stream().pipeThrough(new DecompressionStream('gzip'));
    const bytes = new Uint8Array(await new Response(stream).arrayBuffer());
    if (String.fromCharCode(bytes[0], bytes[1], bytes[2], bytes[3]) !== 'GFSV' || bytes[4] !== 1) throw new Error('unknown data format');
    let p = 5;
    const uv = () => { let v = 0, s = 1, x; do { x = bytes[p++]; v += (x & 127) * s; s *= 128; } while (x & 128); return v; };
    const sections = {};
    while (p < bytes.length) {
      const n = uv(), name = new TextDecoder().decode(bytes.subarray(p, p + n)); p += n;
      const l = uv(); sections[name] = bytes.subarray(p, p + l); p += l;
    }
    return sections;
  }
  function reader(bytes) {
    let p = 0;
    return {u() { let v = 0, s = 1, x; do { x = bytes[p++]; v += (x & 127) * s; s *= 128; } while (x & 128); return v; },
            z() { const v = this.u(); return v & 1 ? -(v + 1) / 2 : v / 2; }, byte() { return bytes[p++]; }};
  }
  const texts = bytes => new TextDecoder().decode(bytes).split('\0');
  const json = bytes => JSON.parse(new TextDecoder().decode(bytes));

  // A model: node ids present (ascending), per-node tables sized for the
  // whole graph, and the adjacency as compressed rows (one entry per kind).
  function buildModel(sec, meta, ids, total, full) {
    const m = {full, N: total, ids, kind: new Array(total), nm: new Array(total), par: new Int32Array(total).fill(-2),
               note: new Int32Array(total), fileOf: new Int32Array(total).fill(-1), L0: new Int32Array(total),
               L1: new Int32Array(total), flags: new Uint16Array(total), storedLeaves: null, storedKids: null};
    const kinds = meta.kinds, names = texts(sec.names), K = sec.kind, P = reader(sec.parent), T = reader(sec.note);
    ids.forEach((i, k) => {
      m.kind[i] = kinds[K[k]]; m.nm[i] = names[k];
      const d = P.u(); m.par[i] = d ? i - d : -1; m.note[i] = T.u();
    });
    if (sec.file) {
      const F = reader(sec.file), Ln = reader(sec.line), S = reader(sec.span), Fl = reader(sec.flags);
      let pf = 0, pl = 0;
      for (const i of ids) { const f = pf + F.z(), base = f === pf ? pl : 0; m.L0[i] = base + Ln.z(); m.L1[i] = m.L0[i] + S.u(); m.fileOf[i] = f - 1; m.flags[i] = Fl.u(); pf = f; pl = m.L0[i]; }
    }
    if (sec.leaves) {
      const Lv = reader(sec.leaves), C = reader(sec.children);
      m.storedLeaves = new Int32Array(total); m.storedKids = new Int32Array(total);
      for (const i of ids) { m.storedLeaves[i] = Lv.u(); m.storedKids[i] = C.u(); }
    }
    // Adjacency: count entries first, then fill.
    const Tg = reader(sec.targets), Ms = sec.masks, Cn = reader(sec.counts);
    const start = new Int32Array(total + 1), rows = [];
    let entries = 0, mp = 0;
    for (const i of ids) {
      const n = Tg.u(), row = []; let prev = -1;
      for (let k = 0; k < n; k++) {
        const b = k === 0 ? i + Tg.z() : prev + 1 + Tg.u(); prev = b;
        const mask = Ms[mp++];
        for (let bit = 1; bit < 64; bit <<= 1) if (mask & bit) { row.push(b, bit, Cn.u() + 1); entries++; }
      }
      rows.push(row);
    }
    const dst = new Int32Array(entries), bit = new Uint8Array(entries), cnt = new Int32Array(entries);
    let e = 0, k = 0;
    for (let i = 0; i < total; i++) {
      start[i] = e;
      if (k < ids.length && ids[k] === i) { const row = rows[k++]; for (let q = 0; q < row.length; q += 3) { dst[e] = row[q]; bit[e] = row[q + 1]; cnt[e] = row[q + 2]; e++; } }
    }
    start[total] = e;
    m.adj = {s: start, d: dst, b: bit, c: cnt};
    if (full) {                      // the reverse rows, for "named by"
      const rs = new Int32Array(total + 1);
      for (let q = 0; q < entries; q++) rs[dst[q] + 1]++;
      for (let i = 0; i < total; i++) rs[i + 1] += rs[i];
      const fill = rs.slice(0, total), rd = new Int32Array(entries), rb = new Uint8Array(entries), rc = new Int32Array(entries);
      for (let a = 0; a < total; a++) for (let q = start[a]; q < start[a + 1]; q++) { const at = fill[dst[q]]++; rd[at] = a; rb[at] = bit[q]; rc[at] = cnt[q]; }
      m.radj = {s: rs, d: rd, b: rb, c: rc};
      m.files = texts(sec.files);
      m.purposes = sec.meta ? json(sec.meta).purposes : {};
    }
    return m;
  }

  // ---------- state
  let G, M, N, NODES, kind, nm, par, fileOf, L0, L1, flags, kids, KC, adj, radj, tin, tout, euler, depth, leaves;
  let modOf, rootOf, bandOf, coreRank, noRank, modEdges, innerE, agCount;
  let full = false, pending = null;
  const expanded = new Set();
  let selected = null;                 // {node} or {a, b}
  let showMini = true, showAgainst = true, showAll = false, lastBundles = new Map(), kindMask = 63, roots = [], baseSum = null;
  let view = {x: 20, y: 20, k: 0.5};
  let rep, VE, CG, X, Y, W, H, rel, visible, bandBoxes, structural;
  const prevCache = new Map();
  const CLASSY = new Set(['class', 'struct', 'union', 'objc-class']);
  const CONTAINER = new Set(['family', 'module', 'component', 'group', 'class', 'struct', 'union', 'objc-class']);
  const CALLABLE = new Set(['function', 'method', 'ctor', 'dtor', 'conversion', 'objc-method']);
  const KIND_NAMES = {1: 'call', 2: 'type', 4: 'ref', 8: 'base', 16: 'override', 32: 'friend'};
  const DOT = {module: '#57606a', component: '#1a7f37', group: '#8c959f', class: '#0b57d0', struct: '#0b57d0', union: '#0b57d0', 'objc-class': '#0b57d0', enum: '#8250df', alias: '#8250df', variable: '#1b7c83'};
  const PAGE_W = 2500, PAD = 12, HEAD = 52;
  const BAND_FILL = ['#eef1f4', '#e9f1fb'];
  const PREVIEW_CHILDREN = 10, COMPACT_LEAVES = 100;

  function shortOf(s) { const c = s.lastIndexOf('::'); return c >= 0 && !s.includes('operator') ? s.slice(c + 2) : s; }
  function largestCycle() {            // the largest set of areas that all reach each other
    const out = new Map(); for (const key of modEdges.keys()) { const a = Math.floor(key / N), b = key % N; let l = out.get(a); if (!l) out.set(a, l = []); l.push(b); }
    const idx = new Map(), low = new Map(), st = [], on = new Set(); let c = 0, best = 1;
    const go = v => { idx.set(v, c); low.set(v, c); c++; st.push(v); on.add(v); for (const w of out.get(v) || []) { if (!idx.has(w)) { go(w); low.set(v, Math.min(low.get(v), low.get(w))); } else if (on.has(w)) low.set(v, Math.min(low.get(v), idx.get(w))); } if (low.get(v) === idx.get(v)) { let n = 0, w; do { w = st.pop(); on.delete(w); n++; } while (w !== v); best = Math.max(best, n); } };
    for (const v of out.keys()) if (!idx.has(v)) go(v);
    return best;
  }
  function buildStatic() {             // references between areas, and inside each family and area between its direct children
    modEdges = new Map(); innerE = new Map(); prevCache.clear();
    const S = adj.s, D = adj.d, B = adj.b, C = adj.c;
    for (const a of NODES) {
      const ma = modOf[a];
      for (let q = S[a]; q < S[a + 1]; q++) {
        if (!(B[q] & kindMask)) continue;
        const b = D[q], mb = modOf[b], n = C[q];
        if (ma !== mb && ma >= 0 && mb >= 0) { const key = ma * N + mb; modEdges.set(key, (modEdges.get(key) || 0) + n); }
        if (rootOf[a] !== rootOf[b]) continue;
        let x = a, y = b; while (depth[x] > depth[y]) x = par[x]; while (depth[y] > depth[x]) y = par[y];
        if (x === y) continue; while (par[x] !== par[y]) { x = par[x]; y = par[y]; }
        const c = par[x]; if (kind[c] !== 'module' && kind[c] !== 'family') continue;
        let g = innerE.get(c); if (!g) innerE.set(c, g = new Map()); g.set(x * N + y, (g.get(x * N + y) || 0) + n);
      }
    }
    agCount = new Int32Array(N); let agPairs = 0;
    for (const key of modEdges.keys()) { const a = Math.floor(key / N), b = key % N; if (against(a, b)) { agCount[a]++; agPairs++; } }
    let areas = 0; for (const i of NODES) if (kind[i] === 'module') areas++;
    $('stats').innerHTML = [[G.bands.length, 'layers'], [areas, 'areas'], [G.counts.entities.toLocaleString(), 'symbols'], [modEdges.size.toLocaleString(), 'area pairs'], [agPairs, 'against rank'], [largestCycle(), 'areas in largest cycle']].map(s => `<span class="stat"><b>${s[0]}</b><span>${s[1]}</span></span>`).join('');
  }
  function useModel(m) {
    M = m; N = m.N; NODES = m.ids; kind = m.kind; nm = m.nm; par = m.par; fileOf = m.fileOf; L0 = m.L0; L1 = m.L1; flags = m.flags;
    adj = m.adj; radj = m.radj || null; full = m.full;
    kids = Array.from({length: N}, () => null);
    for (const i of NODES) kids[i] = [];
    for (const i of NODES) if (par[i] >= 0) kids[par[i]].push(i);
    tin = new Int32Array(N); tout = new Int32Array(N); depth = new Int32Array(N); leaves = new Int32Array(N); euler = new Int32Array(N);
    modOf = new Int32Array(N).fill(-1); rootOf = new Int32Array(N); roots = [];
    let t = 0;
    const walk = (i, d, mo, r) => { tin[i] = t; euler[t++] = i; depth[i] = d; if (kind[i] === 'module') mo = i; modOf[i] = mo; rootOf[i] = r; let c = kids[i].length ? 0 : 1; for (const k of kids[i]) { walk(k, d + 1, mo, r); c += leaves[k]; } leaves[i] = c; tout[i] = t - 1; };
    for (const i of NODES) if (par[i] < 0) { roots.push(i); walk(i, 0, -1, i); }
    if (m.storedLeaves) for (const i of NODES) leaves[i] = m.storedLeaves[i];
    KC = new Int32Array(N); for (const i of NODES) KC[i] = m.storedKids ? m.storedKids[i] : kids[i].length;
    for (const i of NODES) kids[i].sort((a, b) => leaves[b] - leaves[a] || (nm[a] < nm[b] ? -1 : nm[a] > nm[b] ? 1 : 0));
    noRank = new Set(G.norank || []); bandOf = new Int32Array(N).fill(-1); coreRank = new Int32Array(N).fill(-1);
    G.bands.forEach((b, bi) => b.rows.forEach(r => r.modules.forEach((mo, k) => { bandOf[mo] = bi; if (r.ranked) coreRank[mo] = k; })));
    rep = new Int32Array(N); X = new Float32Array(N); Y = new Float32Array(N); W = new Float32Array(N); H = new Float32Array(N); rel = new Array(N);
    lower = null;
    buildStatic();
  }
  async function load() {
    let summary;
    try {
      const sec = await decode(await loadData('summary'));
      G = json(sec.meta);
      const ids = []; const I = reader(sec.ids); let prev = -1;
      for (let k = 0; k < sec.kind.length; k++) { prev = prev + 1 + I.u(); ids.push(prev); }
      summary = buildModel(sec, G, Int32Array.from(ids), G.nodes, false);
    } catch (e) { $('side').innerHTML = `<div class="warn">${esc(e.message)}</div>`; $('meta').textContent = 'not loaded'; return; }
    const c = G.commits;
    $('meta').textContent = `gui_forms ${c.gui_forms.slice(0, 9)} · stx ${c.stx.slice(0, 9)} · STXlib ${c.stxlib.slice(0, 9)}`;
    useModel(summary);
    const legend = [['#5b6672', 'thin line: the lower one names the upper one'], ['#0b57d0', 'selection names'], ['#17803d', 'names selection'], ['#b54708', 'against rank']];
    $('chips').innerHTML = G.bands.map((b, bi) => `<span class="chip" data-band="${bi}">L${bi} ${esc(b.title)}<i>${b.rows.reduce((s, r) => s + r.modules.reduce((q, mo) => q + (kind[mo] === 'family' ? KC[mo] : 1), 0), 0)}</i></span>`).join('')
      + '<span style="margin-left:auto;display:flex;gap:6px;flex-wrap:wrap">' + legend.map(l => `<span class="leg" style="border-color:${l[0]};color:${l[0]}">${l[1]}</span>`).join('') + '</span>';
    render(); fit(); showHome();
    try {
      const sec = await decode(await loadData('symbols'));
      const ids = new Int32Array(G.nodes); for (let i = 0; i < G.nodes; i++) ids[i] = i;
      useModel(buildModel(sec, G, ids, G.nodes, true));
      G.purposes = M.purposes;
    } catch (e) { $('count').textContent = 'symbols not loaded: ' + e.message; return; }
    render();
    const act = pending; pending = null;
    const start = fromHash();
    if (act) act(); else if (start >= 0) reveal(start, true); else if (!selected) showHome();
  }
  function whenFull(action) {          // opening, searching and the lists need the whole graph
    if (full) { action(); return; }
    pending = action;
    $('side').innerHTML = '<div class="note">Loading the symbols…</div>';
  }

  // ---------- names
  const isContainer = i => CONTAINER.has(kind[i]) && KC[i] > 0;
  const isCard = i => kind[i] === 'family' || kind[i] === 'module';
  const compact = i => kind[i] === 'module' && leaves[i] < COMPACT_LEAVES;
  const groupNote = i => M.note[i] ? G.notes[M.note[i] - 1] : '';
  function fullName(i) {
    const k = kind[i];
    if (k === 'module' || k === 'family') return nm[i];
    if (k === 'component') return nm[par[i]] + ' / ' + nm[i];
    if (k === 'group') return fullName(par[i]) + ' · ' + nm[i];
    let p = par[i]; while (p >= 0 && kind[p] === 'group') p = par[p];
    return (p >= 0 && CLASSY.has(kind[p])) ? fullName(p) + '::' + nm[i] : nm[i];
  }
  function label(i, max) {
    const k = kind[i]; let s = nm[i];
    if (k === 'module') { const p = s.split('/'); s = p.length > 2 ? p.slice(2).join('/') : p[p.length - 1]; }
    else if (k !== 'component' && k !== 'group' && k !== 'family') { s = shortOf(s); if (CALLABLE.has(k)) s += '()'; }
    max = max || 36; return s.length > max ? s.slice(0, max - 1) + '…' : s;
  }
  const inside = (a, i) => tin[a] <= tin[i] && tout[i] <= tout[a];
  function against(a, b) {             // a names b
    const ma = modOf[a], mb = modOf[b], ba = bandOf[rootOf[a]], bb = bandOf[rootOf[b]];
    if (noRank.has(ma) || noRank.has(mb)) return false;
    if (ba !== bb) return bb > ba;
    return ma >= 0 && mb >= 0 && coreRank[ma] >= 0 && coreRank[mb] >= 0 && coreRank[mb] > coreRank[ma];
  }

  // ---------- what is visible, and the references between visible things
  function computeRep() {
    const go = (i, r) => { const me = r >= 0 ? r : i; rep[i] = me; const open = r < 0 && expanded.has(i) && kids[i].length > 0; for (const k of kids[i]) go(k, open ? -1 : me); };
    for (const i of roots) go(i, -1);
  }
  function aggregate() {
    const out = new Map(), S = adj.s, D = adj.d, B = adj.b, C = adj.c;
    for (const a of NODES) {
      const ra = rep[a];
      for (let q = S[a]; q < S[a + 1]; q++) {
        if (!(B[q] & kindMask)) continue;
        const rb = rep[D[q]]; if (ra === rb || inside(ra, rb) || inside(rb, ra)) continue;
        const key = ra * N + rb, e = out.get(key);
        if (e) { e.n += C[q]; e.m |= B[q]; } else out.set(key, {a: ra, b: rb, n: C[q], m: B[q]});
      }
    }
    return out;
  }
  function childGraphs(edges) {
    const out = new Map();
    for (const e of edges.values()) {
      let x = e.a, y = e.b;
      while (depth[x] > depth[y]) x = par[x]; while (depth[y] > depth[x]) y = par[y];
      while (par[x] !== par[y]) { x = par[x]; y = par[y]; }
      const c = par[x]; let g = out.get(c); if (!g) out.set(c, g = new Map());
      g.set(x * N + y, (g.get(x * N + y) || 0) + e.n);
    }
    return out;
  }

  // ---------- arranging a set of siblings: what is mostly named goes up, what mostly names goes down
  function arrange(ch, E) {
    const n = ch.length, ix = new Map(); ch.forEach((c, i) => ix.set(c, i));
    const outs = Array.from({length: n}, () => []), ins = Array.from({length: n}, () => []);
    const outW = new Float64Array(n), inW = new Float64Array(n);
    if (E) for (const [key, w] of E) { const a = ix.get(Math.floor(key / N)), b = ix.get(key % N); if (a === undefined || b === undefined || a === b) continue; outs[a].push([b, w]); ins[b].push([a, w]); outW[a] += w; inW[b] += w; }
    const tot = outW.slice(), named = inW.slice(), alive = new Uint8Array(n), up = [], down = [], iso = []; let left = 0;
    for (let v = 0; v < n; v++) { if (!outs[v].length && !ins[v].length) iso.push(ch[v]); else { alive[v] = 1; left++; } }
    const drop = v => { alive[v] = 0; left--; for (const [b, w] of outs[v]) inW[b] -= w; for (const [a, w] of ins[v]) outW[a] -= w; };
    while (left) {
      let moved = false;
      for (let v = 0; v < n; v++) if (alive[v] && outW[v] < 1e-9) { up.push(v); drop(v); moved = true; }
      for (let v = 0; v < n; v++) if (alive[v] && inW[v] < 1e-9) { down.push(v); drop(v); moved = true; }
      if (!moved) { let best = -1, bd = -Infinity; for (let v = 0; v < n; v++) if (alive[v]) { const d = inW[v] - outW[v]; if (d > bd) { bd = d; best = v; } } up.push(best); drop(best); }
    }
    const order = up.concat(down.reverse()), pos = new Int32Array(n); order.forEach((v, i) => pos[v] = i);
    const layer = new Int32Array(n), pick = Array.from({length: n}, () => []), draw = [];
    for (const a of order) {
      const thr = Math.max(2, 0.05 * tot[a]); let L = 0;
      const f = outs[a].filter(e => pos[e[0]] < pos[a] && e[1] >= thr).sort((p, q) => q[1] - p[1]);
      for (const [b] of f) L = Math.max(L, layer[b] + 1);
      layer[a] = L;
      for (const [b, w] of f) { if (pick[a].length >= 3) break; if (pick[a].some(k => pick[k[0]].some(e => e[0] === b))) continue; pick[a].push([b, w]); draw.push([ch[a], ch[b], w]); }
    }
    const rows = [], slot = new Float64Array(n);
    for (const v of order) (rows[layer[v]] || (rows[layer[v]] = [])).push(v);
    rows.forEach((row, r) => {
      if (r === 0) row.sort((p, q) => named[q] - named[p]);
      else row.sort((p, q) => { const bc = v => pick[v].length ? pick[v].reduce((s, e) => s + slot[e[0]], 0) / pick[v].length : 0.5; return bc(p) - bc(q) || pos[p] - pos[q]; });
      if (r === 0 && row.length > 2) { const mid = []; row.forEach((v, i) => i % 2 ? mid.push(v) : mid.unshift(v)); row.splice(0, row.length, ...mid); }
      row.forEach((v, i) => slot[v] = (i + 0.5) / row.length);
    });
    return {rows: rows.filter(Boolean).map(r => r.map(v => ch[v])), iso, draw};
  }
  function placeRows(arr, maxW, gx, gy) {        // rows centred, wrapped at maxW; sizes come from W and H
    const lines = [];
    const cut = (items, gap) => { let cur = [], w = 0; for (const c of items) { if (cur.length && w + W[c] > maxW) { lines.push({items: cur, w: w - gx, gap}); cur = []; w = 0; gap = gx; } cur.push(c); w += W[c] + gx; } if (cur.length) lines.push({items: cur, w: w - gx, gap}); };
    for (const r of arr.rows) cut(r, gy);
    if (arr.iso.length) cut(arr.iso, arr.rows.length ? gy + 4 : 0);
    let width = 0; for (const l of lines) width = Math.max(width, l.w);
    const at = []; let y = 0;
    lines.forEach((l, li) => { if (li) y += l.gap; let x = (width - l.w) / 2, h = 0; for (const c of l.items) { at.push([c, x, y]); x += W[c] + gx; h = Math.max(h, H[c]); } y += h; });
    return {w: width, h: y, at};
  }

  // ---------- sizes
  function preview(i) {                // the small graph shown inside a closed card
    let p = prevCache.get(i); if (p !== undefined) return p;
    const all = kids[i]; p = null;
    if (KC[i] >= 2 && all.length >= 2 && !compact(i)) {
      const ch = all.slice(0, PREVIEW_CHILDREN), arr = arrange(ch, innerE.get(i));
      const w0 = new Map(), h0 = new Map();          // borrow W and H for the small sizes
      for (const c of ch) { w0.set(c, W[c]); h0.set(c, H[c]); W[c] = Math.min(150, Math.max(62, label(c, 22).length * 5.7 + 22)); H[c] = 20; }
      const lay = placeRows(arr, 380, 8, 15);
      const at = new Map(); for (const [c, x, y] of lay.at) at.set(c, [x, y, W[c]]);
      for (const c of ch) { W[c] = w0.get(c); H[c] = h0.get(c); }
      p = {w: lay.w, h: lay.h, at, draw: arr.draw, more: KC[i] - ch.length};
    }
    prevCache.set(i, p); return p;
  }
  function aboutLines(i, width) {
    const text = G.about && G.about[i]; if (!text) return [];
    const per = Math.floor(width / 5.5), words = text.split(' '), out = []; let line = '';
    for (const w of words) { if ((line + ' ' + w).length > per) { out.push(line); line = w; if (out.length === 2) break; } else line = line ? line + ' ' + w : w; }
    if (out.length < 2 && line) out.push(line); else if (out.length === 2) out[1] = out[1].slice(0, per - 1) + '…';
    return out;
  }
  function closedSize(i) {
    const k = kind[i];
    if (isCard(i)) {
      const p = showMini ? preview(i) : null, w = Math.max(compact(i) ? 150 : 210, label(i).length * 7.9 + 30 + (agCount[i] ? 110 : 0), p ? p.w + 36 : 0);
      const about = aboutLines(i, w - 24);
      return [w, 44 + about.length * 13 + (about.length ? 4 : 0) + (p ? p.h + 26 + (p.more ? 12 : 0) : 0)];
    }
    const s = label(i);
    if (k === 'component') return [Math.max(110, s.length * 7.0 + 44), 30];
    if (k === 'group') return [Math.max(110, s.length * 6.7 + 60), 28];
    return [Math.max(64, s.length * 6.7 + 30 + (isContainer(i) ? 26 : 0)), 26];
  }
  function measure(i) {
    if (expanded.has(i) && kids[i].length) {
      for (const k of kids[i]) measure(k);
      let area = 0; for (const c of kids[i]) area += (W[c] + 14) * (H[c] + 24);
      const arr = arrange(kids[i], CG.get(i));
      const lay = placeRows(arr, Math.min(2500, Math.max(720, Math.sqrt(area) * 1.9)), 14, 30);
      lay.draw = arr.draw; rel[i] = lay;
      W[i] = Math.max(lay.w + 2 * PAD + 8, label(i).length * 7.9 + 170); H[i] = lay.h + 44 + PAD + 8;
    } else { const s = closedSize(i); W[i] = s[0]; H[i] = s[1]; rel[i] = null; }
  }
  function position(i, x, y) {
    X[i] = x; Y[i] = y; visible.push(i);
    const lay = rel[i]; if (!lay) return;
    const ox = x + (W[i] - lay.w) / 2, oy = y + 44;
    for (const [c, cx, cy] of lay.at) position(c, ox + cx, oy + cy);
    for (const d of lay.draw) structural.push(d);
  }
  function layoutAll() {
    computeRep(); VE = aggregate(); CG = childGraphs(VE); visible = []; bandBoxes = []; structural = [];
    let y = 0; const top = CG.get(-1);
    G.bands.forEach((b, bi) => {
      const y0 = y; y += HEAD + 16; let widest = 0;
      for (const r of b.rows) {
        r._lay = null; if (!r.modules.length) continue;
        if (r.title) y += 16;
        r._y = y;
        for (const mo of r.modules) measure(mo);
        let lay;
        if (r.ranked || r.fixed) { const at = []; let x = 0, yy = 0, h = 0, wide = 0; for (const mo of r.modules) { if (x && x + W[mo] > PAGE_W) { wide = Math.max(wide, x - 26); x = 0; yy += h + 26; h = 0; } at.push([mo, x, yy]); x += W[mo] + 26; h = Math.max(h, H[mo]); } lay = {w: Math.max(wide, x - 26), h: yy + h, at, draw: []}; }
        else { const arr = arrange(r.modules, top); lay = placeRows(arr, PAGE_W, 22, 44); lay.draw = arr.draw; }
        r._lay = lay; r._w = lay.w; y += lay.h + 22; widest = Math.max(widest, lay.w);
      }
      bandBoxes.push({bi, y0, y1: y, widest}); y += 18;
    });
    let width = PAGE_W; for (const b of bandBoxes) width = Math.max(width, b.widest);
    bandBoxes.right = width + 56; bandBoxes.bottom = y;
    G.bands.forEach(b => { for (const r of b.rows) { if (!r._lay) continue; const ox = 28 + (width - r._w) / 2; r._x = ox; for (const [c, cx, cy] of r._lay.at) position(c, ox + cx, r._y + cy); for (const d of r._lay.draw) structural.push(d); } });
  }

  // ---------- drawing
  const f1 = v => v.toFixed(1);
  function cardSvg(i, touch, sel) {
    const [frame, body] = cardBody(i, touch, sel);
    if (rel[i] != null) return frame + body;
    const lab = label(i), big = Math.min(38, (W[i] - 22) / (lab.length * 0.62));
    return frame + `<text class="far m" x="${f1(X[i] + W[i] / 2)}" y="${f1(Y[i] + H[i] / 2 + big * 0.35)}" font-size="${f1(big)}" font-weight="700" text-anchor="middle" fill="${kind[i] === 'family' ? '#14532d' : '#1f2328'}">${esc(lab)}</text><g class="d">${body}</g>`;
  }
  function cardBody(i, touch, sel) {
    const k = kind[i], x = X[i], y = Y[i], w = W[i], h = H[i], open = rel[i] != null, fam = k === 'family';
    const stroke = sel ? '#0b57d0' : (touch ? (touch.o >= touch.i ? '#7fa6ea' : '#6dbb8a') : (fam ? '#9bc9ad' : '#c3ccd6'));
    const fill = touch && !open ? (touch.o >= touch.i ? '#eef4ff' : '#edf8f0') : (fam ? '#f1faf4' : '#ffffff');
    const frame = `<rect class="b" x="${f1(x)}" y="${f1(y)}" width="${f1(w)}" height="${f1(h)}" rx="9" fill="${fill}" stroke="${stroke}" stroke-width="${sel ? 2.4 : 1.3}"/>`;
    let s = `<text class="m" x="${f1(x + 12)}" y="${f1(y + 19)}" font-size="12.5" font-weight="700" fill="${fam ? '#14532d' : '#1f2328'}">${esc(label(i))}</text>`;
    let tags = fam ? `${KC[i]} areas · ${leaves[i].toLocaleString()} symbols` : `${leaves[i].toLocaleString()} symbols · ${KC[i]} parts`;
    if (coreRank[i] >= 0) tags = `rank ${coreRank[i] + 1} · ` + tags;
    s += `<text class="m" x="${f1(x + 12)}" y="${f1(y + 33)}" font-size="9.5" fill="#5b6672">${tags}</text>`;
    if (k === 'module' && agCount[i]) s += `<text class="m" x="${f1(x + w - 12)}" y="${f1(y + 19)}" font-size="9.5" font-weight="700" fill="#b54708" text-anchor="end">against rank ×${agCount[i]}</text>`;
    if (open) return [frame, s];
    const about = aboutLines(i, w - 24); let cy = y + 47;
    for (const line of about) { s += `<text x="${f1(x + 12)}" y="${f1(cy)}" font-size="10.5" fill="#3b444d">${esc(line)}</text>`; cy += 13; }
    const p = showMini ? preview(i) : null; if (!p) return [frame, s];
    const py = y + 42 + about.length * 13 + (about.length ? 4 : 0), ph = p.h + 18 + (p.more ? 12 : 0);
    s += `<rect x="${f1(x + 9)}" y="${f1(py)}" width="${f1(w - 18)}" height="${f1(ph)}" rx="6" fill="#fbfcfd" stroke="#e2e7ec"/>`;
    const ox = x + (w - p.w) / 2, oy = py + 9; let d = '';
    for (const [a, b] of p.draw) { const pa = p.at.get(a), pb = p.at.get(b); if (!pa || !pb) continue; const x1 = ox + pa[0] + pa[2] / 2, y1 = oy + pa[1], x2 = ox + pb[0] + pb[2] / 2, y2 = oy + pb[1] + 20, m = (y1 + y2) / 2; d += `M${f1(x1)},${f1(y1)}C${f1(x1)},${f1(m)} ${f1(x2)},${f1(m)} ${f1(x2)},${f1(y2)}`; }
    if (d) s += `<path d="${d}" fill="none" stroke="#9aa8b5" stroke-width="0.9"/>`;
    for (const [c, [mx, my, mw]] of p.at) {
      s += `<g class="node" data-i="${c}"><title>${esc(kind[c] + '  ' + fullName(c))}</title><rect class="b" x="${f1(ox + mx)}" y="${f1(oy + my)}" width="${f1(mw)}" height="20" rx="4" fill="#f1f4f7" stroke="#cdd5dd"/>`;
      s += `<circle cx="${f1(ox + mx + 8)}" cy="${f1(oy + my + 10)}" r="2.6" fill="${DOT[kind[c]] || '#57606a'}"/><text class="m" x="${f1(ox + mx + 15)}" y="${f1(oy + my + 13.5)}" font-size="9.5" font-weight="600">${esc(label(c, 22))}</text></g>`;
    }
    if (p.more) s += `<text x="${f1(x + w - 16)}" y="${f1(py + ph - 6)}" font-size="9.5" fill="#5b6672" text-anchor="end">and ${p.more} more</text>`;
    return [frame, s];
  }
  function nodeSvg(i, touch) {
    const k = kind[i], open = rel[i] != null, sel = selected && selected.node === i;
    let s = `<g class="node" data-i="${i}"><title>${esc(kind[i] + '  ' + fullName(i))}</title>`;
    if (isCard(i)) s += cardSvg(i, touch, sel);
    else if (open) {
      s += `<rect class="b" x="${f1(X[i])}" y="${f1(Y[i])}" width="${f1(W[i])}" height="${f1(H[i])}" rx="7" fill="${CLASSY.has(k) ? '#f4f8ff' : '#f7f9fb'}" stroke="${sel ? '#0b57d0' : (CLASSY.has(k) ? '#9db8e8' : '#c3ccd6')}" stroke-width="${sel ? 2.4 : 1.2}"/>`;
      s += `<circle cx="${f1(X[i] + 13)}" cy="${f1(Y[i] + 15)}" r="3.2" fill="${DOT[k] || '#57606a'}"/><text class="m" x="${f1(X[i] + 22)}" y="${f1(Y[i] + 19)}" font-size="12" font-weight="700">${esc(label(i, 60))}</text>`;
      s += `<text class="m" x="${f1(X[i] + 22)}" y="${f1(Y[i] + 32)}" font-size="9.5" fill="#5b6672">${k === 'group' ? esc(groupNote(i)) : k} · ${KC[i]} inside</text>`;
    } else {
      const cont = isContainer(i), priv = (flags[i] & 2) && !cont;
      const fill = touch ? (touch.o >= touch.i ? '#e3edff' : '#e2f5e7') : (cont ? '#f1f4f7' : '#ffffff');
      s += `<rect class="b" x="${f1(X[i])}" y="${f1(Y[i])}" width="${f1(W[i])}" height="${f1(H[i])}" rx="5" fill="${fill}" stroke="${sel ? '#0b57d0' : (cont ? '#b9c3cd' : '#d5dbe1')}" stroke-width="${sel ? 2.4 : 1.1}"${priv ? ' stroke-dasharray="3 2"' : ''}/>`;
      s += `<circle cx="${f1(X[i] + 10)}" cy="${f1(Y[i] + H[i] / 2)}" r="2.8" fill="${DOT[k] || '#57606a'}"/>`;
      s += `<text class="m" x="${f1(X[i] + 18)}" y="${f1(Y[i] + H[i] / 2 + 4)}" font-size="11" font-weight="${cont ? 600 : 400}" fill="${priv ? '#5b6672' : '#1f2328'}">${esc(label(i))}</text>`;
      if (cont) s += `<text class="m" x="${f1(X[i] + W[i] - 8)}" y="${f1(Y[i] + H[i] / 2 + 3.5)}" font-size="9.5" fill="#8c959f" text-anchor="end">${KC[i]}</text>`;
    }
    if (touch && !open) {
      let bx = X[i] + W[i] - 4; const by = Y[i] - 7;
      for (const [n, col] of [[touch.i, '#17803d'], [touch.o, '#0b57d0']]) {
        if (!n) continue; const txt = n > 9999 ? Math.round(n / 1000) + 'k' : String(n), w = txt.length * 5.8 + 8; bx -= w;
        s += `<rect x="${f1(bx)}" y="${f1(by)}" width="${f1(w)}" height="13" rx="6.5" fill="${col}"/><text x="${f1(bx + w / 2)}" y="${f1(by + 9.6)}" font-size="9.5" fill="#fff" text-anchor="middle" font-weight="600">${txt}</text>`; bx -= 3;
      }
    }
    return s + '</g>';
  }
  function curve(a, b) {               // from the one that names to the one named
    const ax = X[a] + W[a] / 2, ay = Y[a] + H[a] / 2, bx = X[b] + W[b] / 2, by = Y[b] + H[b] / 2;
    if (Y[b] + H[b] <= Y[a] + 1) { const y1 = Y[a], y2 = Y[b] + H[b], m = (y1 + y2) / 2; return `M${f1(ax)},${f1(y1)} C${f1(ax)},${f1(m)} ${f1(bx)},${f1(m)} ${f1(bx)},${f1(y2)}`; }
    if (Y[a] + H[a] <= Y[b] + 1) { const y1 = Y[a] + H[a], y2 = Y[b], m = (y1 + y2) / 2; return `M${f1(ax)},${f1(y1)} C${f1(ax)},${f1(m)} ${f1(bx)},${f1(m)} ${f1(bx)},${f1(y2)}`; }
    const right = bx > ax, x1 = right ? X[a] + W[a] : X[a], x2 = right ? X[b] : X[b] + W[b], lift = Math.min(46, Math.abs(x2 - x1) / 2 + 12);
    return `M${f1(x1)},${f1(ay)} C${f1((x1 + x2) / 2)},${f1(ay - lift)} ${f1((x1 + x2) / 2)},${f1(by - lift)} ${f1(x2)},${f1(by)}`;
  }
  function edgeSvg(e, color, op) {
    const d = curve(e.a, e.b), sw = Math.min(3, 0.9 + Math.log2(e.n + 1) / 4.5);
    return `<path class="edgehit" data-e="${e.a},${e.b}" d="${d}"/><path d="${d}" fill="none" stroke="${color}" stroke-width="${sw.toFixed(2)}" opacity="${op}" marker-end="url(#sv-ah)" pointer-events="none"/>`;
  }
  function render(keep) {
    let anchor = null;
    if (keep != null && visible && visible.includes(keep)) anchor = {i: keep, sx: X[keep] * view.k + view.x, sy: Y[keep] * view.k + view.y};
    layoutAll();
    let s = '';
    for (const bb of bandBoxes) {
      const b = G.bands[bb.bi], w = bandBoxes.right;
      let count = 0, sym = 0; for (const r of b.rows) for (const mo of r.modules) { count += kind[mo] === 'family' ? KC[mo] : 1; sym += leaves[mo]; }
      s += `<rect x="0" y="${bb.y0}" width="${w}" height="${bb.y1 - bb.y0}" rx="12" fill="${BAND_FILL[bb.bi % 2]}" stroke="#d3dae1"/>`;
      s += `<path d="M0,${bb.y0 + 12} a12,12 0 0 1 12,-12 h${w - 24} a12,12 0 0 1 12,12 v${HEAD - 12} h${-w} z" fill="${bb.bi % 2 ? '#d5e3f5' : '#dde2e7'}"/>`;
      s += `<rect x="14" y="${bb.y0 + 10}" width="56" height="32" rx="7" fill="#1f2937"/><text class="m" x="42" y="${bb.y0 + 33}" font-size="20" font-weight="700" fill="#fff" text-anchor="middle">L${bb.bi}</text>`;
      s += `<text x="84" y="${bb.y0 + 36}" font-size="28" font-weight="700">${esc(b.title)}</text>`;
      s += `<text class="d" x="${104 + b.title.length * 16.5}" y="${bb.y0 + 34}" font-size="13" fill="#4b5560">${esc(b.note || '')}</text>`;
      s += `<text x="${w - 18}" y="${bb.y0 + 34}" font-size="17" font-weight="700" fill="#374151" text-anchor="end">${count} ${count === 1 ? 'area' : 'areas'} · ${sym.toLocaleString()} symbols</text>`;
      for (const r of b.rows) if (r.title && r._lay) s += `<text x="${f1(r._x)}" y="${r._y - 7}" font-size="11" font-weight="600" fill="#4b5560">${esc(r.title)}</text>`;
      for (const r of b.rows) if (r.ranked) for (let k = 1; k < r.modules.length; k++) { const mo = r.modules[k]; s += `<text x="${f1(X[mo] - 13)}" y="${f1(Y[mo] + 24)}" font-size="15" fill="#8c959f" text-anchor="middle">‹</text>`; }
    }
    // the strongest references between siblings: thin, always there, the lower one names the upper one
    let sd = ''; const shown = new Set(visible), stubs = new Map();
    for (const [a, b] of structural) {
      if (!shown.has(a) || !shown.has(b)) continue;
      if (Y[a] - (Y[b] + H[b]) > 72) { let l = stubs.get(a); if (!l) stubs.set(a, l = []); l.push(b); } else sd += curve(a, b);
    }
    if (sd) s += `<path d="${sd}" fill="none" stroke="#8fa1b0" stroke-width="1.05" opacity="0.9"/>`;
    const sel = selected && selected.node != null ? selected.node : -1;
    const touch = new Map(), touching = [];
    if (sel >= 0) for (const e of VE.values()) {
      const ia = inside(sel, e.a), ib = inside(sel, e.b); if (ia === ib) continue;
      const other = ia ? e.b : e.a; let tc = touch.get(other); if (!tc) touch.set(other, tc = {o: 0, i: 0});
      if (ia) tc.o += e.n; else tc.i += e.n; touching.push({e, out: ia, other});
    }
    for (const i of visible) s += nodeSvg(i, touch.get(i));
    for (const [a, list] of stubs) {
      let x = X[a] + 10;
      for (const b of list) {
        const txt = '↑ ' + label(b, 20), w = txt.length * 5.5 + 12;
        s += `<g class="node d" data-port="${b}"><title>names ${esc(fullName(b))}</title><path d="M${f1(x + 8)},${f1(Y[a])}v-4" stroke="#8fa1b0" stroke-width="1.05"/><rect class="b" x="${f1(x)}" y="${f1(Y[a] - 17)}" width="${f1(w)}" height="13" rx="6.5" fill="#fff" stroke="#9aa8b5"/><text class="m" x="${f1(x + 6)}" y="${f1(Y[a] - 7.3)}" font-size="8.8" fill="#3b444d">${esc(txt)}</text></g>`;
        x += w + 5;
      }
    }
    // a selection: single lines inside its own band (the strongest), one trunk to each other band
    const pick = [], near = {true: [], false: []}; lastBundles = new Map();
    const selBand = sel >= 0 ? bandOf[rootOf[sel]] : -1;
    for (const tch of touching) {
      const ob = bandOf[rootOf[tch.other]];
      if (ob === selBand) { near[tch.out].push(tch); continue; }
      const key = (tch.out ? 'o' : 'i') + ob; let bd = lastBundles.get(key);
      if (!bd) lastBundles.set(key, bd = {out: tch.out, band: ob, n: 0, sx: 0, items: []});
      bd.n += tch.e.n; bd.sx += (X[tch.other] + W[tch.other] / 2) * tch.e.n; bd.items.push(tch);
    }
    const lined = new Set(); let hiddenNear = 0;
    for (const out of [true, false]) { const l = near[out].sort((p, q) => q.e.n - p.e.n); hiddenNear += Math.max(0, l.length - 14); for (const tch of l.slice(0, 14)) lined.add(tch.e); }
    for (const e of VE.values()) {
      let color = null, op = 0.75, order = 0;
      if (selected && selected.a != null && (inside(selected.a, e.a) || inside(e.a, selected.a)) && (inside(selected.b, e.b) || inside(e.b, selected.b))) { color = '#0b57d0'; op = 1; order = 4; }
      else if (lined.has(e)) { color = inside(sel, e.a) ? '#0b57d0' : '#17803d'; op = 0.85; order = 3; }
      else if (sel >= 0 && inside(sel, e.a) !== inside(sel, e.b)) continue;
      else if (showAgainst && against(e.a, e.b)) { color = '#b54708'; op = sel >= 0 ? 0.3 : 0.75; order = 2; }
      else if (showAll) { color = '#8c959f'; op = 0.28; order = 0; }
      if (color) pick.push([order, e, color, op]);
    }
    pick.sort((p, q) => p[0] - q[0] || q[1].n - p[1].n);
    const cap = 3000, drawn = pick.length > cap ? pick.slice(pick.length - cap) : pick;
    for (const [, e, color, op] of drawn) s += edgeSvg(e, color, op);
    for (const [key, bd] of lastBundles) {
      const bb = bandBoxes.find(b => b.bi === bd.band), col = bd.out ? '#0b57d0' : '#17803d', up = bd.band < selBand;
      const x1 = X[sel] + W[sel] / 2 + (bd.out ? -10 : 10), y1 = up ? Y[sel] : Y[sel] + H[sel];
      const x2 = Math.min(bandBoxes.right - 60, Math.max(80, bd.sx / bd.n)) + (bd.out ? -16 : 16), y2 = up ? bb.y1 - 3 : bb.y0 + 3, m = (y1 + y2) / 2;
      const d = `M${f1(x1)},${f1(y1)} C${f1(x1)},${f1(m)} ${f1(x2)},${f1(m)} ${f1(x2)},${f1(y2)}`;
      const sw = Math.min(7, 1.6 + Math.log2(bd.n + 1) / 2.6), txt = `${bd.items.length} · ${bd.n.toLocaleString()}`, tw = txt.length * 6.2 + 14, ty = up ? y2 - 22 : y2 + 5;
      s += `<g data-b="${key}" style="cursor:pointer"><path d="${d}" fill="none" stroke="transparent" stroke-width="14"/><path d="${d}" fill="none" stroke="${col}" stroke-width="${sw.toFixed(1)}" opacity="0.8" ${bd.out ? 'marker-end' : 'marker-start'}="url(#${bd.out ? 'sv-ah' : 'sv-ahr'})"/>`;
      s += `<rect x="${f1(x2 - tw / 2)}" y="${f1(ty)}" width="${f1(tw)}" height="17" rx="8.5" fill="#fff" stroke="${col}" stroke-width="1.2"/><text x="${f1(x2)}" y="${f1(ty + 12.2)}" font-size="10.5" fill="${col}" text-anchor="middle" font-weight="600">${txt}</text></g>`;
    }
    $('world').innerHTML = s;
    $('count').textContent = (sel >= 0 ? `${drawn.length} lines` + (lastBundles.size ? `, ${lastBundles.size} trunks` : '') + (hiddenNear ? ` · ${hiddenNear} weaker ones as counts` : '') : '') + (full ? '' : ' loading symbols…');
    if (anchor) { view.x = anchor.sx - X[anchor.i] * view.k; view.y = anchor.sy - Y[anchor.i] * view.k; }
    applyView();
  }
  function applyView() { $('world').classList.toggle('far', view.k < 0.42); $('world').setAttribute('transform', `translate(${view.x.toFixed(1)},${view.y.toFixed(1)}) scale(${view.k.toFixed(4)})`); }
  function fit() { const r = $('stage').getBoundingClientRect(); view.k = Math.min((r.width - 24) / bandBoxes.right, 1.2); view.x = 12; view.y = 12; applyView(); }
  function center(i) {
    const r = $('stage').getBoundingClientRect();
    view.k = Math.max(view.k, Math.min(1, r.width / (W[i] + 320)));
    if (W[i] * view.k > r.width - 40) view.k = (r.width - 40) / W[i];
    view.x = r.width / 2 - (X[i] + W[i] / 2) * view.k; view.y = Math.max(30, r.height / 2 - H[i] * view.k / 2) - Y[i] * view.k; applyView();
  }

  // ---------- a box has an address: the names from its band's card down to it, after #sv=
  const HASH = '#sv=';
  const pathOf = i => { const seg = []; for (let p = i; p >= 0; p = par[p]) seg.unshift(encodeURIComponent(nm[p])); return seg.join('/'); };
  function fromHash() {
    if (!location.hash.startsWith(HASH)) return -1;
    let cur = -1;
    for (const raw of location.hash.slice(HASH.length).split('/')) { let name; try { name = decodeURIComponent(raw); } catch (e) { break; } const hit = (cur < 0 ? roots : kids[cur]).find(c => nm[c] === name); if (hit === undefined) break; cur = hit; }
    return cur;
  }
  const setHash = h => history.replaceState(null, '', location.pathname + location.search + h);
  window.addEventListener('hashchange', () => { if (!full) return; const i = fromHash(); if (i >= 0 && !(selected && selected.node === i)) reveal(i, true); });

  // ---------- acting on a click
  function openBox(i) { expanded.add(i); while (kids[i].length === 1 && isContainer(kids[i][0])) { i = kids[i][0]; expanded.add(i); } }
  function closeBox(i) { for (let t = tin[i]; t <= tout[i]; t++) expanded.delete(euler[t]); }
  function clickNode(i) {
    if (!full) { whenFull(() => clickNode(i)); return; }
    if (!visible.includes(i)) { reveal(i, true, par[i]); return; }    // a small node inside a closed card
    selected = {node: i};
    if (isContainer(i)) { if (expanded.has(i)) closeBox(i); else openBox(i); }
    render(i); showNode(i);
  }
  function reveal(i, open, keep) {
    if (!full) { whenFull(() => reveal(i, open, keep)); return; }
    for (let p = par[i]; p >= 0; p = par[p]) expanded.add(p);
    if (open && isContainer(i)) openBox(i);
    selected = {node: i}; render(keep); if (keep == null) center(i); showNode(i);
  }
  function selectEdge(a, b) {
    if (!full) { whenFull(() => selectEdge(a, b)); return; }
    selected = {a, b}; render(); showEdge(a, b);
  }

  // ---------- side panel
  function crumbs(i) {
    const chain = []; for (let p = par[i]; p >= 0; p = par[p]) chain.unshift(p);
    return chain.length ? `<div class="crumbs">${chain.map(p => `<a data-go="${p}">${esc(label(p))}</a>`).join(' › ')}</div>` : '';
  }
  const whereOf = i => fileOf[i] < 0 ? '' : `${M.files[fileOf[i]]}:${L0[i]}${L1[i] > L0[i] ? '–' + L1[i] : ''}`;
  function grouped(i, list) {
    const out = new Map(), S = list.s, D = list.d, B = list.b, C = list.c;
    for (let t = tin[i]; t <= tout[i]; t++) {
      const a = euler[t];
      for (let q = S[a]; q < S[a + 1]; q++) {
        const o = D[q]; if (inside(i, o) || !(B[q] & kindMask)) continue;
        let g = rep[o]; if (inside(g, i)) g = o;
        const e = out.get(g); if (e) e.n += C[q]; else out.set(g, {g, n: C[q]});
      }
    }
    return [...out.values()].sort((p, q) => q.n - p.n);
  }
  const kindsOf = m => Object.keys(KIND_NAMES).filter(b => m & b).map(b => KIND_NAMES[b]).join(', ');
  function listHtml(i, items, outward) {
    if (!items.length) return '<div class="note">none</div>';
    const shown = items.slice(0, 60);
    return shown.map(e => { const ag = outward ? against(i, e.g) : against(e.g, i); return `<div class="row ${ag ? 'w' : (outward ? '' : 'g')}" data-edge="${outward ? i + ',' + e.g : e.g + ',' + i}"><span class="n">${e.n}</span><span class="t">${esc(fullName(e.g))}</span><span class="kd">${kind[e.g] === 'module' ? 'area' : kind[e.g]}</span></div>`; }).join('') + (items.length > shown.length ? `<div class="note">and ${items.length - shown.length} more</div>` : '');
  }
  function showHome() {
    const rows = [];
    for (const [key, n] of modEdges) { const a = Math.floor(key / N), b = key % N; if (against(a, b)) rows.push([n, a, b]); }
    rows.sort((p, q) => q[0] - p[0]);
    const short = mo => nm[mo].replace(/^gui_forms\//, '');
    if (full && location.hash.startsWith(HASH)) setHash('');   // an address waits for the symbols
    let h = `<h2>Against the layer order</h2><div class="where">${rows.length} pairs of areas, of ${modEdges.size.toLocaleString()} that name each other${kindMask !== 63 ? ', under this filter' : ''}.</div>`;
    const others = Object.keys(G.snapshots || {}).filter(x => x !== G.summary.commit);
    if (others.length) h += `<div class="btns"><select id="sv-base"><option value="">Compare with an earlier snapshot…</option>${others.map(x => `<option${baseSum && baseSum.commit === x ? ' selected' : ''}>${esc(x)}</option>`).join('')}</select></div>`;
    if (baseSum) {
      const now = G.summary.against, was = baseSum.against, gone = Object.keys(was).filter(k => !(k in now)), came = Object.keys(now).filter(k => !(k in was)), moved = Object.keys(now).filter(k => k in was && was[k] !== now[k]);
      h += `<h3>Since ${esc(baseSum.commit)}</h3><div class="note">${gone.length} gone, ${came.length} new, ${moved.length} changed in count. Area pairs then ${baseSum.pairs.toLocaleString()}, now ${G.summary.pairs.toLocaleString()}.</div>`;
      h += gone.map(k => `<div class="row g"><span class="n">${was[k]}</span><span class="t"><s>${esc(k)}</s></span><span class="kd">gone</span></div>`).join('');
      h += came.map(k => `<div class="row w"><span class="n">${now[k]}</span><span class="t">${esc(k)}</span><span class="kd">new</span></div>`).join('');
      h += moved.map(k => `<div class="row"><span class="n">${now[k]}</span><span class="t">${esc(k)}</span><span class="kd">was ${was[k]}</span></div>`).join('');
    }
    h += `<div class="note">A band is a layer, lowest first. A card is an area (in controls, a family of areas from the control manifest) and shows the graph inside it. Click a card or anything in it to open the graph inside; click a function to see where it is defined; click a line, a trunk or a row to see the symbols behind it. Ctrl or Command with the wheel zooms; drag to pan.</div><h3>Pairs, by references</h3>`;
    h += rows.map(r => { const ex = [...new Set(exceptionFor(r[1], r[2]).map(x => x.id))]; return `<div class="row w" data-edge="${r[1]},${r[2]}"><span class="n">${r[0]}</span><span class="t">${esc(short(r[1]))} <span style="color:#b54708">names</span> ${esc(short(r[2]))}</span><span class="kd">${ex.join(' ')}</span></div>`; }).join('');
    $('side').innerHTML = h; $('side').scrollTop = 0;
  }
  function showBundle(key) {
    const bd = lastBundles.get(key); if (!bd || !selected || selected.node == null) return;
    const i = selected.node, out = new Map(); for (const tch of bd.items) out.set(tch.other, (out.get(tch.other) || 0) + tch.e.n);
    let h = crumbs(i) + `<h2>${esc(fullName(i))}</h2><div class="where">${bd.out ? 'names' : 'is named by'} ${out.size} in ${esc(G.bands[bd.band].title)} · ${bd.n.toLocaleString()} references</div><div class="btns"><button data-go="${i}">Back to it</button></div>`;
    h += [...out].sort((p, q) => q[1] - p[1]).map(([o, n]) => `<div class="row ${bd.out ? '' : 'g'}" data-edge="${bd.out ? i + ',' + o : o + ',' + i}"><span class="n">${n}</span><span class="t">${esc(fullName(o))}</span><span class="kd">${kind[o] === 'module' ? 'area' : kind[o]}</span></div>`).join('');
    $('side').innerHTML = h; $('side').scrollTop = 0;
  }
  function showNode(i) {
    setHash(HASH + pathOf(i));
    const cont = isContainer(i), k = kind[i] === 'module' ? 'area' : kind[i];
    let h = crumbs(i) + `<h2>${esc(fullName(i))}</h2><div class="where">${k === 'group' ? esc(groupNote(i) || 'group') : k}${whereOf(i) ? ' · ' + esc(whereOf(i)) : ''}${cont ? ' · ' + leaves[i].toLocaleString() + ' symbols inside' : ''}</div>`;
    const why = (G.purposes && G.purposes[i]) || (G.about && G.about[i]); if (why) h += `<div class="note">${esc(why)}</div>`;
    h += `<div class="btns">${cont ? `<button data-toggle="${i}">${expanded.has(i) ? 'Close' : 'Open'} the graph inside</button>` : ''}<button data-center="${i}">Centre</button>${fileOf[i] >= 0 && CODE_BASE ? `<button data-file="${i}">Whole file</button>` : ''}</div><div id="sv-code"></div>`;
    const outs = grouped(i, adj), ins = grouped(i, radj);
    h += `<h3>Names (${outs.length})</h3>${listHtml(i, outs, true)}<h3>Named by (${ins.length})</h3>${listHtml(i, ins, false)}`;
    $('side').innerHTML = h; $('side').scrollTop = 0;
    if (fileOf[i] >= 0) showCode(fileOf[i], L0[i], L1[i], null, null, false, i);
  }
  function pairs(a, b) {
    const out = new Map(), S = adj.s, D = adj.d, B = adj.b, C = adj.c;
    for (let t = tin[a]; t <= tout[a]; t++) { const s = euler[t]; for (let q = S[s]; q < S[s + 1]; q++) { if (!(B[q] & kindMask) || !inside(b, D[q])) continue; const key = s * N + D[q], e = out.get(key); if (e) { e[2] += C[q]; e[3] |= B[q]; } else out.set(key, [s, D[q], C[q], B[q]]); } }
    return [...out.values()].sort((p, q) => q[2] - p[2]);
  }
  function exceptionFor(a, b) {
    const key = i => { const mo = modOf[i]; if (mo < 0) return G.bands[bandOf[rootOf[i]]].id; const p = nm[mo].split('/'); return p[0] !== 'gui_forms' ? p[0] : (p[1] === 'core' ? 'core/' + p[2] : p[1]); };
    const fa = key(a), fb = key(b), hit = (pat, v) => pat === v || (pat.endsWith('/*') && v.startsWith(pat.slice(0, -1)));
    return G.exceptions.filter(x => hit(x.from, fa) && hit(x.to, fb));
  }
  function showEdge(a, b) {
    const ps = pairs(a, b); let total = 0; for (const p of ps) total += p[2];
    let h = `<h2>${esc(fullName(a))}</h2><div class="where">names</div><h2>${esc(fullName(b))}</h2><div class="where">${ps.length.toLocaleString()} symbol pairs, ${total.toLocaleString()} references</div>`;
    if (against(a, b)) {
      h += `<div class="warn">Against rank: ${esc(G.bands[bandOf[rootOf[a]]].title)} names ${esc(G.bands[bandOf[rootOf[b]]].title)}${bandOf[rootOf[a]] === bandOf[rootOf[b]] ? ', an area ranked above it' : ', a layer above it'}.</div>`;
      for (const x of exceptionFor(a, b)) h += `<div class="note"><b>${esc(x.id)}</b> ${x.names.length ? 'covers ' + esc(x.names.join(', ')) + '. ' : ''}${esc(x.reason)}</div>`;
    }
    h += `<div class="btns"><button data-go="${a}">Show the one that names</button><button data-go="${b}">Show the one named</button></div><div id="sv-code"></div><h3>Made of</h3>`;
    h += ps.slice(0, 300).map(p => `<div class="row" data-pair="${p[0]},${p[1]}"><span class="n">${p[2]}</span><span class="t">${esc(fullName(p[0]))} <span style="color:#5b6672">→</span> ${esc(fullName(p[1]))}</span><span class="kd">${kindsOf(p[3])}</span></div>`).join('');
    if (ps.length > 300) h += `<div class="note">and ${ps.length - 300} more</div>`;
    $('side').innerHTML = h; $('side').scrollTop = 0;
    if (ps.length) showPair(ps[0][0], ps[0][1]);
  }
  function showPair(s, d) { if (fileOf[s] >= 0) showCode(fileOf[s], L0[s], L1[s], shortOf(nm[d]), fullName(s), false, s); }
  function sourceLink(path, a, b) {   // where no code folder is given: a link to the file at the snapshot's commit
    const cut = path.indexOf(':'), repo = path.slice(0, cut), rest = path.slice(cut + 1), base = G.source && G.source[repo];
    if (!base) return '';
    return ` <a href="${esc(base)}/blob/${esc(G.commits[repo])}/${esc(rest)}#L${a}${b > a ? '-L' + b : ''}" target="_blank" rel="noopener">Open on GitHub</a>`;
  }
  const codeCache = new Map();
  async function showCode(f, a, b, term, caption, all, sym) {
    const box = $('code'); if (!box) return;
    const path = M.files[f];
    if (!CODE_BASE) { box.innerHTML = `<div class="where">${caption ? esc(caption) + ' · ' : ''}${esc(path)}:${a}${b > a ? '–' + b : ''}${sourceLink(path, a, b)}</div>`; return; }
    let text = codeCache.get(f);
    if (text === undefined) { try { const r = await fetch(CODE_BASE + path.replace(':', '/')); text = r.ok ? await r.text() : null; } catch (e) { text = null; } codeCache.set(f, text); }
    if (text == null) { box.innerHTML = `<div class="note">${esc(path)} is not in the code folder (the build writes it, or it was not copied).</div>`; return; }
    const lines = text.split('\n');
    let from = Math.max(1, a), to = Math.min(lines.length, Math.max(b, a)); const last = to;
    while (from > 1 && from > a - 14 && /^\s*(\/\/|\/\*|\*|template\b|\[\[)/.test(lines[from - 2])) from--;
    if (!all && to - from > 240) to = from + 199;
    const jump = new Map(), S = adj.s, D = adj.d;
    if (sym != null) for (let t = tin[sym]; t <= tout[sym]; t++) { const s = euler[t]; for (let q = S[s]; q < S[s + 1]; q++) { const w = shortOf(nm[D[q]]); if (/^[A-Za-z_]\w*$/.test(w) && !jump.has(w)) jump.set(w, D[q]); } }
    let out = '';
    for (let n = from; n <= to; n++) {
      const line = lines[n - 1].split(/([A-Za-z_][A-Za-z0-9_]*)/).map((tok, ti) => { if (!(ti & 1)) return esc(tok); let h = esc(tok); if (jump.has(tok)) h = `<a data-go="${jump.get(tok)}">${h}</a>`; return tok === term ? `<mark>${h}</mark>` : h; }).join('');
      out += `<span class="l"><b>${n}</b>${line || ' '}</span>`;
    }
    box.innerHTML = `<div class="where">${caption ? esc(caption) + ' · ' : ''}${esc(path)}:${from}–${last}</div><pre class="code">${out}</pre>` + (to < last ? `<div class="note">First ${to - from + 1} of ${last - from + 1} lines. <a data-more="1">Show all</a></div>` : '');
    box._more = () => showCode(f, a, b, term, caption, true, sym);
  }

  // ---------- input
  const stage = $('stage');
  let drag = null;
  stage.addEventListener('pointerdown', e => { drag = {x: e.clientX, y: e.clientY, vx: view.x, vy: view.y, moved: false}; stage.setPointerCapture(e.pointerId); });
  stage.addEventListener('pointermove', e => {
    if (!drag) return;
    const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
    if (!drag.moved && Math.abs(dx) + Math.abs(dy) < 5) return;
    drag.moved = true; stage.classList.add('drag'); view.x = drag.vx + dx; view.y = drag.vy + dy; applyView();
  });
  stage.addEventListener('pointerup', e => {
    const d = drag; drag = null; stage.classList.remove('drag');
    if (!d || d.moved || !G) return;
    const el = document.elementFromPoint(e.clientX, e.clientY);
    const eh = el && el.closest('[data-e]'), nh = el && el.closest('[data-i]'), bh = el && el.closest('[data-b]'), ph = el && el.closest('[data-port]');
    if (ph) reveal(Number(ph.dataset.port), false);
    else if (bh) showBundle(bh.dataset.b);
    else if (eh) { const [a, b] = eh.dataset.e.split(',').map(Number); selectEdge(a, b); }
    else if (nh) clickNode(Number(nh.dataset.i));
  });
  function zoomAt(cx, cy, f) { const k = Math.min(3, Math.max(0.04, view.k * f)); view.x = cx - (cx - view.x) * (k / view.k); view.y = cy - (cy - view.y) * (k / view.k); view.k = k; applyView(); }
  stage.addEventListener('wheel', e => {
    e.preventDefault(); const r = stage.getBoundingClientRect();
    if (e.ctrlKey || e.metaKey) zoomAt(e.clientX - r.left, e.clientY - r.top, Math.exp(-e.deltaY * 0.01));
    else { view.x -= e.deltaX; view.y -= e.deltaY; applyView(); }
  }, {passive: false});
  const mid = f => { const r = stage.getBoundingClientRect(); zoomAt(r.width / 2, r.height / 2, f); };
  $('zin').onclick = () => mid(1.3); $('zout').onclick = () => mid(1 / 1.3); $('fit').onclick = () => G && fit();
  $('collapse').onclick = () => { if (!G) return; expanded.clear(); selected = null; render(); fit(); showHome(); };
  const toggle = (id, text, flip) => $(id).onclick = e => { const on = flip(); e.target.textContent = `${text}: ${on ? 'On' : 'Off'}`; e.target.classList.toggle('on', on); if (G) render(); };
  toggle('subs', 'Sub-DAGs', () => showMini = !showMini); toggle('ag', 'Against rank', () => showAgainst = !showAgainst); toggle('all', 'All references', () => showAll = !showAll);
  $('chips').addEventListener('click', e => { const t = e.target.closest('[data-band]'); if (!t) return; const bb = bandBoxes[Number(t.dataset.band)], r = stage.getBoundingClientRect(); view.k = Math.min(1, (r.width - 24) / bandBoxes.right * 1.6); view.x = Math.min(12, (r.width - bandBoxes.right * view.k) / 2); view.y = 12 - bb.y0 * view.k; applyView(); });
  $('side').addEventListener('change', e => {
    if (e.target.id !== 'sv-base') return;
    baseSum = e.target.value ? G.snapshots[e.target.value] : null; showHome();
  });
  $('kinds').onchange = e => { kindMask = Number(e.target.value); if (!G) return; buildStatic(); render(); if (!selected) showHome(); };
  $('side').addEventListener('click', e => {
    const t = e.target.closest('[data-go],[data-toggle],[data-center],[data-file],[data-edge],[data-pair],[data-more]'); if (!t) return;
    const d = t.dataset;
    if (d.more) $('code')._more();
    else if (d.go) reveal(Number(d.go), false);
    else if (d.toggle) clickNode(Number(d.toggle));
    else if (d.center) center(Number(d.center));
    else if (d.file) showCode(fileOf[Number(d.file)], 1, 1e9, null, null, true);
    else if (d.edge) { const [a, b] = d.edge.split(',').map(Number); selectEdge(a, b); }
    else if (d.pair) { const [s, x] = d.pair.split(',').map(Number); showPair(s, x); }
  });
  let lower = null;
  const RANK = {family: 0, module: 0, component: 1, class: 3, struct: 3, union: 3, 'objc-class': 3, enum: 4, group: 9};
  $('q').addEventListener('input', e => {
    const q = e.target.value.trim().toLowerCase(), box = $('hits');
    if (q.length < 2) { box.style.display = 'none'; return; }
    if (!full) { box.innerHTML = '<div>Loading the symbols…</div>'; box.style.display = 'block'; whenFull(() => e.target.dispatchEvent(new Event('input'))); return; }
    if (!lower) lower = nm.map(s => s.toLowerCase());
    const hits = [];
    for (let i = 0; i < N && hits.length < 4000; i++) { const p = lower[i].indexOf(q); if (p >= 0) hits.push([(RANK[kind[i]] ?? 5) * 1000 + (lower[i].endsWith(q) ? 0 : 200) + Math.min(199, lower[i].length), i]); }
    hits.sort((a, b) => a[0] - b[0]);
    box.innerHTML = hits.slice(0, 40).map(h => `<div data-hit="${h[1]}"><span class="k">${kind[h[1]] === 'module' ? 'area' : kind[h[1]]}</span>${esc(fullName(h[1]))}</div>`).join('') || '<div>nothing found</div>';
    box.style.display = 'block';
  });
  $('hits').addEventListener('click', e => { const t = e.target.closest('[data-hit]'); if (!t) return; $('hits').style.display = 'none'; reveal(Number(t.dataset.hit), true); });
  document.addEventListener('keydown', e => { if (e.key === 'Escape') $('hits').style.display = 'none'; });
  load();
}());

// The browser hosts' page halves (src/surface/web/page/*.js, Emscripten
// --js-library inputs) against their program halves, and the static build's
// page half (web_region_host.js) in a fake page. Runs under Node, no build:
// node tools/test_web_page_halves.mjs
//
// Each check is of a class of fault, and each has a negative control: the
// same check over a copy of the source with the property broken must fail,
// so a check that has stopped seeing anything fails too.
//
// 1. The bridge: every page-half function the program imports takes the
//    arguments its C declaration gives, and every export the page calls is
//    called with the arguments its definition takes. A mismatch links and
//    runs, with arguments missing or dropped.
// 2. Records follow the element: every pointer and wheel record goes out
//    after the bound window's element box and the document's size as they
//    are now, though nothing resized (a section above moved the element).
// 3. The drawing scale is the device pixel ratio up to 2, at the start and
//    in every resize record, whatever the zoom.
// 4. A zoom restarts once, after the gesture's last change; without the
//    page's restart hook the instance lays out again at the new scale.
// 5. A stopped instance takes no record: after a restart's stop, every
//    event the page can still deliver (to the window, the document, the
//    media queries and every element still in the page, a stale canvas
//    among them) calls nothing of the program and schedules nothing.
// 6. A program that stopped (a turn that throws, or the end of the run)
//    takes no turn and no record after it.
// 7. The threaded host (web_host.js): a program that stopped (Module.onAbort)
//    takes no record from any listener, and its resize watch ends.
import { readFileSync, readdirSync, existsSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join, relative } from 'node:path';
import vm from 'node:vm';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..');
const pageDirectory = join(root, 'src', 'surface', 'web', 'page');

let failures = 0;
function require(condition, message) {
  if (condition) return;
  console.error('test_web_page_halves: ' + message);
  failures += 1;
}

function read(path) {
  return readFileSync(path, 'utf8');
}

function filesUnder(directory, suffixes) {
  const found = [];
  if (!existsSync(directory)) return found;
  for (const entry of readdirSync(directory, { withFileTypes: true })) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) {
      found.push(...filesUnder(path, suffixes));
    } else if (suffixes.some((suffix) => entry.name.endsWith(suffix))) {
      found.push(path);
    }
  }
  return found.sort();
}

// --- 1. The bridge -------------------------------------------------------

// The text from `open` (a '(') to its matching ')', skipping strings and
// comments; null when it does not close.
function argumentText(text, open) {
  let depth = 0;
  for (let at = open; at < text.length; ++at) {
    const c = text[at];
    if (c === '"' || c === "'" || c === '`') {
      for (++at; at < text.length && text[at] !== c; ++at) {
        if (text[at] === '\\') ++at;
      }
      continue;
    }
    if (c === '/' && text[at + 1] === '/') {
      while (at < text.length && text[at] !== '\n') ++at;
      continue;
    }
    if (c === '(' || c === '[' || c === '{') ++depth;
    if (c === ')' || c === ']' || c === '}') {
      --depth;
      if (depth === 0) return text.slice(open + 1, at);
    }
  }
  return null;
}

// The number of top-level arguments in an argument list's text; `templates`
// (C++) counts a comma between < and > as inside.
function arity(list, templates) {
  const trimmed = list.trim();
  if (trimmed === '' || trimmed === 'void') return 0;
  let depth = 0;
  let count = 1;
  for (let at = 0; at < trimmed.length; ++at) {
    const c = trimmed[at];
    if (c === '"' || c === "'" || c === '`') {
      for (++at; at < trimmed.length && trimmed[at] !== c; ++at) {
        if (trimmed[at] === '\\') ++at;
      }
      continue;
    }
    if (c === '(' || c === '[' || c === '{' || (templates && c === '<')) ++depth;
    if (c === ')' || c === ']' || c === '}' || (templates && c === '>')) --depth;
    if (c === ',' && depth === 0) ++count;
  }
  return count;
}

// The program half's C declarations of the page-half functions it imports
// (gf_*_js_*), name to arity, from declarations at the start of a line.
function importDeclarations(sources) {
  const declared = new Map();
  const findings = [];
  const pattern = /^[ \t]*(?!return\b)(?:[A-Za-z_][\w:<>]*[ \t*&]+)+(gf_\w+_js_\w+)[ \t]*\(/gm;
  for (const [path, text] of sources) {
    for (const match of text.matchAll(pattern)) {
      const list = argumentText(text, match.index + match[0].length - 1);
      if (list === null) continue;
      const count = arity(list, true);
      const earlier = declared.get(match[1]);
      if (earlier !== undefined && earlier.count !== count) {
        findings.push(match[1] + ' is declared with ' + earlier.count + ' arguments in ' + earlier.path + ' and ' +
                      count + ' in ' + path);
      }
      declared.set(match[1], { count, path });
    }
  }
  return { declared, findings };
}

// The program's exports the page may call (GF_*_EXPORT definitions), name
// to arity.
function exportDefinitions(sources) {
  const defined = new Map();
  const pattern = /\bGF_\w*EXPORT[ \t]+(?:[A-Za-z_][\w:<>]*[ \t*&]+)+(gf_\w+)[ \t]*\(/g;
  for (const [path, text] of sources) {
    for (const match of text.matchAll(pattern)) {
      if (text.slice(0, match.index).endsWith('#define ')) continue;
      const list = argumentText(text, match.index + match[0].length - 1);
      if (list === null) continue;
      defined.set(match[1], { count: arity(list, true), path });
    }
  }
  return defined;
}

// What the bridge between one page half and the program gets wrong.
function bridgeFindings(name, page, declared, defined) {
  const findings = [];
  let imports = 0;
  for (const match of page.matchAll(/^  (gf_\w+_js_\w+): (?:\(([^)]*)\)|([A-Za-z_]\w*)) =>/gm)) {
    ++imports;
    const parameters = match[2] !== undefined ? arity(match[2], false) : 1;
    const declaration = declared.get(match[1]);
    if (declaration === undefined) {
      findings.push(name + ' defines ' + match[1] + ', which no program declares');
    } else if (declaration.count !== parameters) {
      findings.push(name + ' takes ' + parameters + ' arguments in ' + match[1] + ', declared with ' +
                    declaration.count + ' in ' + declaration.path);
    }
  }
  let calls = 0;
  for (const match of page.matchAll(/(?<![\w$.])_(gf_\w+)\(/g)) {
    const definition = defined.get(match[1]);
    if (definition === undefined) {
      findings.push(name + ' calls _' + match[1] + ', which no program exports');
      continue;
    }
    ++calls;
    const list = argumentText(page, match.index + match[0].length - 1);
    const count = list === null ? -1 : arity(list, false);
    if (count !== definition.count) {
      findings.push(name + ' calls _' + match[1] + ' with ' + count + ' arguments; it takes ' + definition.count +
                    ' (' + definition.path + ')');
    }
  }
  if (imports === 0) findings.push(name + ': no page-half function read (the definitions changed form?)');
  if (calls === 0) findings.push(name + ': no call of an export read (the calls changed form?)');
  return findings;
}

// A replacement that puts one more argument first in a call.
function prependArgument(call) {
  return call + '0, ';
}

const programSources = [];
for (const path of [...filesUnder(join(root, 'src', 'host', 'web'), ['.hpp', '.cpp', '.h']),
                    ...filesUnder(join(root, 'src', 'surface', 'web'), ['.hpp', '.cpp', '.h'])]) {
  programSources.push([relative(root, path), read(path)]);
}
const imports = importDeclarations(programSources);
const exports = exportDefinitions(programSources);
for (const finding of imports.findings) require(false, finding);
require(exports.size > 0, 'the program\'s exports are read');

const pageHalves = filesUnder(pageDirectory, ['.js']);
require(pageHalves.length > 0, 'the page halves are found under ' + relative(root, pageDirectory));
for (const path of pageHalves) {
  const name = relative(root, path);
  const page = read(path);
  for (const finding of bridgeFindings(name, page, imports.declared, exports)) require(false, finding);
  // Negative controls: one more parameter on the first import, one more
  // argument in the first call of an export.
  const widened = page.replace(/^(  gf_\w+_js_\w+: \()/m, '$1extra, ');
  require(bridgeFindings(name, widened, imports.declared, exports).length > 0,
          name + ': the bridge check misses a page-half function with one argument more');
  const called = page.replace(/(?<![\w$.])_gf_\w+\(/, prependArgument);
  require(bridgeFindings(name, called, imports.declared, exports).length > 0,
          name + ': the bridge check misses a call of an export with one argument more');
}

// --- The fake page ------------------------------------------------------

function plainEvent() {
  return {
    pageX: 150, pageY: 260, clientX: 150, clientY: 260, button: 0, pointerId: 1, timeStamp: 0, deltaX: 0, deltaY: 30, deltaMode: 0,
    shiftKey: false, ctrlKey: false, altKey: false, metaKey: false, code: 'KeyA', key: 'a', repeat: false,
    isComposing: false, keyCode: 65, data: 'a', clipboardData: null,
    preventDefault() {}, stopImmediatePropagation() {},
  };
}

class FakeTarget {
  constructor() {
    this.listeners = [];
  }
  addEventListener(type, handler, options) {
    const settings = options !== null && typeof options === 'object' ? options : {};
    const record = { type, handler, once: !!settings.once, removed: false };
    if (settings.signal) {
      if (settings.signal.aborted) return;
      settings.signal.addEventListener('abort', () => { record.removed = true; });
    }
    this.listeners.push(record);
  }
  removeEventListener(type, handler) {
    for (const record of this.listeners) {
      if (record.type === type && record.handler === handler) record.removed = true;
    }
  }
  dispatch(type, fields) {
    const event = Object.assign(plainEvent(), fields || {});
    for (const record of this.listeners.slice()) {
      if (record.removed || record.type !== type) continue;
      if (record.once) record.removed = true;
      record.handler(event);
    }
  }
  // Every type a listener was ever added for, live or not.
  types() {
    return [...new Set(this.listeners.map((record) => record.type))];
  }
  liveTypes() {
    return [...new Set(this.listeners.filter((record) => !record.removed).map((record) => record.type))];
  }
}

function matches(element, selector) {
  if (selector === '[data-gf-window]') return element.hasAttribute('data-gf-window');
  if (selector === 'canvas.gf-stale') return element.tagName === 'CANVAS' && element.classes.has('gf-stale');
  if (selector === 'canvas.gf-window.gf-stale') {
    return element.tagName === 'CANVAS' && element.classes.has('gf-window') && element.classes.has('gf-stale');
  }
  if (selector === 'canvas.gf-window:not(.gf-stale)') {
    return element.tagName === 'CANVAS' && element.classes.has('gf-window') && !element.classes.has('gf-stale');
  }
  throw new Error('the fake page has no selector ' + selector);
}

function fakeGl(page) {
  const known = {
    getExtension(name) {
      if (name !== 'WEBGL_lose_context') return null;
      return { loseContext() { page.lostContexts += 1; } };
    },
    getShaderParameter() { return true; },
    getProgramParameter() { return true; },
  };
  return new Proxy(known, {
    get(target, name) {
      if (name in target) return target[name];
      if (typeof name === 'string' && /^[A-Z0-9_]+$/.test(name)) return 1;
      return () => ({});
    },
  });
}

class FakeElement extends FakeTarget {
  constructor(page, tag) {
    super();
    this.page = page;
    this.tagName = tag.toUpperCase();
    this.style = {};
    this.attributes = new Map();
    this.children = [];
    this.parent = null;
    this.box = [0, 0, 0, 0];
    this.value = '';
    this.width = 0;
    this.height = 0;
    this.classes = new Set();
    const classes = this.classes;
    this.classList = {
      add(name) { classes.add(name); },
      remove(name) { classes.delete(name); },
      contains(name) { return classes.has(name); },
    };
    this.context = null;
    page.elements.push(this);
  }
  set className(value) {
    this.classes.clear();
    for (const name of value.split(/\s+/)) {
      if (name !== '') this.classes.add(name);
    }
  }
  get className() {
    return [...this.classes].join(' ');
  }
  setAttribute(name, value) { this.attributes.set(name, String(value)); }
  getAttribute(name) { return this.attributes.has(name) ? this.attributes.get(name) : null; }
  hasAttribute(name) { return this.attributes.has(name); }
  removeAttribute(name) { this.attributes.delete(name); }
  append(child) {
    if (child.parent) child.remove();
    child.parent = this;
    this.children.push(child);
  }
  remove() {
    if (!this.parent) return;
    const siblings = this.parent.children;
    siblings.splice(siblings.indexOf(this), 1);
    this.parent = null;
  }
  get parentElement() {
    return this.parent;
  }
  get isConnected() {
    let node = this;
    while (node.parent) node = node.parent;
    return node === this.page.document.documentElement;
  }
  getBoundingClientRect() {
    const left = this.box[0] - this.page.window.scrollX;
    const top = this.box[1] - this.page.window.scrollY;
    return { left, top, width: this.box[2], height: this.box[3], right: left + this.box[2],
             bottom: top + this.box[3] };
  }
  descendants() {
    const found = [];
    const pending = [...this.children];
    while (pending.length > 0) {
      const next = pending.shift();
      found.push(next);
      pending.push(...next.children);
    }
    return found;
  }
  querySelectorAll(selector) { return this.descendants().filter((element) => matches(element, selector)); }
  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
  focus() { this.page.document.activeElement = this; }
  select() {}
  setPointerCapture() {}
  getContext(kind) {
    if (kind !== 'webgl2') return null;
    if (!this.context) this.context = fakeGl(this.page);
    return this.context;
  }
}

class FakeMediaQuery extends FakeTarget {
  constructor(media) {
    super();
    this.media = media;
    this.matches = true;
  }
}

class FakeResizeObserver {
  constructor(page, callback) {
    this.callback = callback;
    this.disconnected = false;
    page.observers.push(this);
  }
  observe() {}
  disconnect() { this.disconnected = true; }
}

function makePage(ratio) {
  const page = {
    now: 0,
    timers: [],
    nextTimer: 1,
    frames: new Map(),
    nextFrame: 1,
    queries: [],
    observers: [],
    elements: [],
    strings: [],
    log: [],
    lostContexts: 0,
    turn: () => -1,
  };
  page.window = Object.assign(new FakeTarget(), {
    devicePixelRatio: ratio,
    innerWidth: 1200,
    innerHeight: 800,
    scrollX: 0,
    scrollY: 0,
    location: { assign() {} },
    open() {},
    matchMedia(media) {
      const query = new FakeMediaQuery(media);
      page.queries.push(query);
      return query;
    },
  });
  page.document = Object.assign(new FakeTarget(), {
    hidden: false,
    title: 'GUI.Forms',
    hasFocus() { return false; },
    activeElement: null,
    execCommand() { return false; },
    createElement(tag) { return new FakeElement(page, tag); },
    querySelectorAll(selector) { return page.document.documentElement.querySelectorAll(selector); },
  });
  const html = new FakeElement(page, 'html');
  Object.assign(html, { scrollWidth: 1200, clientWidth: 1200, scrollHeight: 1000, clientHeight: 800 });
  page.document.documentElement = html;
  page.document.body = new FakeElement(page, 'body');
  html.append(page.document.body);
  page.string = (text) => {
    page.strings.push(text);
    return page.strings.length;
  };
  page.setTimeout = (callback, delay) => {
    const id = page.nextTimer++;
    page.timers.push({ id, due: page.now + (delay || 0), callback });
    return id;
  };
  page.clearTimeout = (id) => {
    page.timers = page.timers.filter((timer) => timer.id !== id);
  };
  // Runs the timers due within the next `milliseconds`, in order of due time.
  page.advance = (milliseconds) => {
    const end = page.now + milliseconds;
    for (;;) {
      let next = null;
      for (const timer of page.timers) {
        if (timer.due <= end && (next === null || timer.due < next.due)) next = timer;
      }
      if (next === null) break;
      page.timers = page.timers.filter((timer) => timer !== next);
      page.now = next.due;
      next.callback();
    }
    page.now = end;
  };
  // Runs the animation frames asked for so far (not those they ask for).
  page.runFrames = () => {
    const due = [...page.frames.values()];
    page.frames.clear();
    for (const callback of due) callback(page.now);
  };
  // Every record into the program after `start` in the log.
  page.calls = (start) => page.log.slice(start || 0);
  return page;
}

// Loads one instance of the region page half into its own context over
// `page`, with the program's exports as recorders.
function loadRegionHost(source, page) {
  return loadPageHalf(source, page, '$GFRegion', 'GFRegion');
}

// Loads a page half (its library entry `entry`, the global `global` its
// functions name) into its own context over `page`.
function loadPageHalf(source, page, entry, global) {
  const sandbox = {
    window: page.window,
    document: page.document,
    navigator: { languages: ['en'], clipboard: null },
    Module: {},
    console,
    Intl,
    AbortController,
    HEAPF64: new Float64Array(16),
    HEAP32: new Int32Array(64),
    HEAPU32: new Uint32Array(64),
    HEAPU8: new Uint8Array(256),
    performance: { now: () => page.now },
    setTimeout: page.setTimeout,
    clearTimeout: page.clearTimeout,
    requestAnimationFrame(callback) {
      const id = page.nextFrame++;
      page.frames.set(id, callback);
      return id;
    },
    cancelAnimationFrame(id) { page.frames.delete(id); },
    getComputedStyle(element) { return { position: element.style.position || 'static' }; },
    ResizeObserver: class {
      constructor(callback) { return new FakeResizeObserver(page, callback); }
    },
    stringToNewUTF8: (text) => page.string(text),
    UTF8ToString: (pointer) => page.strings[pointer - 1],
    stringToUTF8: () => 0,
    _free() {},
  };
  for (const name of exports.keys()) {
    sandbox['_' + name] = (...values) => {
      page.log.push({ name, values });
      if (name === 'gf_region_turn') return page.turn();
      return undefined;
    };
  }
  let library = null;
  sandbox.addToLibrary = (entries) => { library = entries; };
  vm.createContext(sandbox);
  // The threaded host's file system, which hookClose wraps.
  sandbox.FS = { close() {}, rename() {}, unlink() {}, rmdir() {}, syncfs(populate, done) { done(null); } };
  vm.runInContext(source.replace(/\{\{\{[^}]*\}\}\}/g, '0'), sandbox, { filename: global + '.js' });
  sandbox[global] = library[entry];
  return { library, region: library[entry], sandbox };
}

// A started instance with one bound window (in an element that takes the
// wheel), drawn and shown, and one popup, drawn and shown.
function startPage(source, ratio) {
  const page = makePage(ratio);
  const host = loadRegionHost(source, page);
  const element = page.document.createElement('div');
  element.setAttribute('data-gf-window', 'home.contact');
  element.setAttribute('data-gf-wheel', '');
  element.box = [100, 200, 300, 150];
  page.document.body.append(element);
  const library = host.library;
  library.gf_region_js_start(0, 8, 16);
  const scale = host.sandbox.HEAPF64[2];
  const bound = library.gf_region_js_bind(page.string('home.contact'), 1, 24, 32, 40, 48);
  library.gf_region_js_started();
  library.gf_region_js_place(1, 100, 200, 300, 150, 1);
  library.gf_region_js_place(2, 10, 10, 50, 50, 1);
  library.gf_region_js_present(1, 0, 16, 4, 4, 0, 0, 0);
  library.gf_region_js_present(2, 0, 16, 4, 4, 0, 0, 0);
  page.runFrames();
  const canvas = element.children.find((child) => child.tagName === 'CANVAS') || null;
  return { page, host, library, element, canvas, bound, scale };
}

// The page half's source with `from` replaced by `to`; a control whose
// change finds nothing is itself a failure (the source moved on).
function broken(source, from, to, label) {
  const changed = source.replace(from, to);
  if (changed === source) throw new Error('the negative control "' + label + '" changes nothing');
  return changed;
}

function sameBox(values, box) {
  return values.length === box.length && values.every((value, index) => value === box[index]);
}

// --- 2. Records follow the element ---------------------------------------

function recordsFollowTheElement(source) {
  const findings = [];
  const run = startPage(source, 1);
  if (run.bound !== 1 || run.canvas === null) return ['the bound window was not made'];
  const html = run.page.document.documentElement;
  const recorded = [];
  for (const type of run.canvas.liveTypes()) {
    // The element moves and the document grows, and nothing resizes.
    run.element.box = [run.element.box[0] + 3, run.element.box[1] + 37, run.element.box[2], run.element.box[3]];
    html.scrollHeight += 50;
    const start = run.page.log.length;
    run.canvas.dispatch(type, {});
    const calls = run.page.calls(start);
    const first = calls.findIndex((call) => call.name === 'gf_web_post_pointer' || call.name === 'gf_web_post_wheel');
    if (first < 0) continue;
    recorded.push(type);
    const before = calls.slice(0, first);
    const area = before.some((call) => call.name === 'gf_region_post_area' && call.values[0] === 1 &&
                                       sameBox(call.values.slice(1), run.element.box));
    if (!area) findings.push(type + ': the record went out before the element\'s box ' + run.element.box.join(','));
    const resized = before.some((call) => call.name === 'gf_web_post_resize' && call.values[1] === html.scrollHeight);
    if (!resized) findings.push(type + ': the record went out before the document\'s height ' + html.scrollHeight);
  }
  for (const type of ['pointerdown', 'pointermove', 'pointerup', 'wheel']) {
    if (!recorded.includes(type)) findings.push('no ' + type + ' record was read (the coverage guard)');
  }
  return findings;
}

// --- 3. The drawing scale ------------------------------------------------

const RATIOS = [1, 1.25, 1.5, 1.75, 2, 2.4, 3, 4, 5, 6];

function scaleIsCapped(source) {
  const findings = [];
  for (const ratio of RATIOS) {
    const run = startPage(source, ratio);
    const wanted = Math.min(ratio, 2);
    if (run.scale !== wanted) findings.push('at ' + ratio + ' the start reports ' + run.scale + ', not ' + wanted);
    const start = run.page.log.length;
    run.page.document.documentElement.scrollWidth += 10;
    run.page.window.dispatch('resize', {});
    const resizes = run.page.calls(start).filter((call) => call.name === 'gf_web_post_resize');
    if (resizes.length !== 1) {
      findings.push('at ' + ratio + ' a resize posts ' + resizes.length + ' records');
    } else if (resizes[0].values[2] !== wanted) {
      findings.push('at ' + ratio + ' a resize record reports ' + resizes[0].values[2] + ', not ' + wanted);
    }
  }
  return findings;
}

// --- 4. A zoom restarts once, after the gesture ------------------------

function zoomRestartsOnce(source) {
  const findings = [];
  const run = startPage(source, 1);
  let restarts = 0;
  run.host.sandbox.Module.gfRegionRestart = () => { restarts += 1; };
  // A gesture: five changes 100 ms apart, each on the query armed last.
  for (let step = 1; step <= 5; ++step) {
    run.page.window.devicePixelRatio = 1 + step * 0.25;
    const query = run.page.queries[run.page.queries.length - 1];
    if (query.media.indexOf(String(run.page.window.devicePixelRatio - 0.25)) < 0) {
      findings.push('the query armed before step ' + step + ' does not watch the ratio then (' + query.media + ')');
    }
    query.dispatch('change', {});
    run.page.advance(100);
  }
  if (restarts !== 0) findings.push(restarts + ' restarts during the gesture');
  run.page.advance(run.host.region.restartDelay);
  if (restarts !== 1) findings.push(restarts + ' restarts after the gesture, not one');
  run.page.advance(5000);
  if (restarts !== 1) findings.push(restarts + ' restarts in all, not one');

  // Without the page's hook: the same instance at the new scale.
  const plain = startPage(source, 1);
  plain.page.window.devicePixelRatio = 3;
  const start = plain.page.log.length;
  plain.page.queries[plain.page.queries.length - 1].dispatch('change', {});
  plain.page.advance(plain.host.region.restartDelay + 100);
  if (plain.host.region.ended) findings.push('without a restart hook the instance stopped');
  const resizes = plain.page.calls(start).filter((call) => call.name === 'gf_web_post_resize');
  if (!resizes.some((call) => call.values[2] === 2)) {
    findings.push('without a restart hook no resize record at the new scale (2)');
  }
  return findings;
}

// --- 5. A stopped instance takes no record -------------------------------

// Delivers every event a page can still deliver: to the window, the
// document, every media query and every element still in the page. Each
// listener type ever added on each counts, removed or not.
function deliverEverything(page) {
  const targets = [page.window, page.document, ...page.queries,
                   ...page.elements.filter((element) => element.isConnected)];
  let delivered = 0;
  for (const target of targets) {
    for (const type of target.types()) {
      target.dispatch(type, {});
      delivered += 1;
    }
  }
  for (const observer of page.observers) {
    if (!observer.disconnected) observer.callback([]);
  }
  return delivered;
}

function stoppedTakesNothing(source) {
  const findings = [];
  const run = startPage(source, 1.5);
  let restarts = 0;
  run.host.sandbox.Module.gfRegionRestart = () => { restarts += 1; };
  run.page.window.devicePixelRatio = 2;
  run.page.queries[run.page.queries.length - 1].dispatch('change', {});
  run.page.advance(run.host.region.restartDelay + 50);
  if (restarts !== 1) return ['the zoom made ' + restarts + ' restarts, not one'];
  const stale = run.element.querySelector('canvas.gf-stale');
  if (stale === null) findings.push('the bound window\'s canvas does not stay in its element (the coverage guard)');
  const start = run.page.log.length;
  const delivered = deliverEverything(run.page);
  if (delivered === 0) findings.push('nothing to deliver (the coverage guard)');
  run.page.runFrames();
  // The next instance's start (gf_region_js_start) times the stale canvas;
  // no window of its draws there, so the canvas goes at staleLimit.
  run.host.region.expireStale();
  run.page.advance(run.host.region.staleLimit + 1000);
  for (const call of run.page.calls(start)) {
    findings.push('after stop the page called ' + call.name + '(' + call.values.join(', ') + ')');
  }
  if (run.page.frames.size !== 0) findings.push('after stop ' + run.page.frames.size + ' frames are asked for');
  if (run.page.timers.length !== 0) findings.push('after stop ' + run.page.timers.length + ' timers wait');
  if (run.page.observers.some((observer) => !observer.disconnected)) findings.push('after stop an observer watches');
  const left = run.page.document.querySelectorAll('canvas.gf-window:not(.gf-stale)').length +
               run.page.document.querySelectorAll('canvas.gf-stale').length;
  if (left !== 0) findings.push('after the stale limit ' + left + ' canvases are left in the page');
  return findings;
}

// --- 6. A program that stopped takes nothing ------------------------------

function endedProgramTakesNothing(source) {
  const findings = [];
  for (const ending of ['throws', 'returns -2']) {
    const run = startPage(source, 1);
    if (ending === 'throws') {
      run.page.turn = () => { throw new Error('abort'); };
    } else {
      run.page.turn = () => -2;
    }
    run.library.gf_region_js_wake();
    try {
      run.page.runFrames();
    } catch (error) {
      if (ending !== 'throws') findings.push(ending + ': the turn threw ' + error.message);
    }
    // A program that would want a turn at once, if asked.
    run.page.turn = () => 0;
    const start = run.page.log.length;
    run.library.gf_region_js_wake();
    run.library.gf_region_js_want_frames(1);
    deliverEverything(run.page);
    run.page.runFrames();
    run.page.advance(1000);
    run.page.runFrames();
    for (const call of run.page.calls(start)) {
      findings.push(ending + ': after the program stopped the page called ' + call.name);
    }
    if (run.page.frames.size !== 0) findings.push(ending + ': frames are asked for after the program stopped');
  }
  return findings;
}

// --- 7. The threaded host: a program that stopped takes nothing -----------

// The threaded host (web_host.js) has no restart: its program runs on its own
// thread for the page's life. When that program stops (Emscripten's
// Module.onAbort: an abort, a fail-fast), every listener that posts to it
// ends, and the canvas's resize watch with it.
function threadedStopTakesNothing(source) {
  const findings = [];
  const page = makePage(1);
  const host = loadPageHalf(source, page, '$GFWeb', 'GFWeb');
  const canvas = page.document.createElement('canvas');
  canvas.box = [0, 0, 640, 480];
  page.document.body.append(canvas);
  host.region.canvas = canvas;
  host.region.listen();
  // The coverage guard: a press reaches the program before it stops.
  const before = page.log.length;
  canvas.dispatch('pointerdown', {});
  if (!page.calls(before).some((call) => call.name === 'gf_web_post_pointer')) {
    findings.push('a press posts no pointer record (the coverage guard)');
  }
  const aborted = host.sandbox.Module.onAbort;
  if (typeof aborted !== 'function') return findings.concat(['the page sets no Module.onAbort']);
  aborted('abort');
  const start = page.log.length;
  if (deliverEverything(page) === 0) findings.push('nothing to deliver (the coverage guard)');
  page.runFrames();
  page.advance(1000);
  for (const call of page.calls(start)) {
    findings.push('after the program stopped the page called ' + call.name + '(' + call.values.join(', ') + ')');
  }
  if (page.observers.some((observer) => !observer.disconnected)) {
    findings.push('after the program stopped the canvas\'s resize watch still runs');
  }
  return findings;
}

// --- Running them --------------------------------------------------------

function expectClean(label, check, source) {
  let findings = [];
  try {
    findings = check(source);
  } catch (error) {
    findings = ['threw ' + (error && error.stack ? error.stack : error)];
  }
  for (const finding of findings) require(false, label + ': ' + finding);
}

function expectFound(label, check, source) {
  let findings = [];
  try {
    findings = check(source);
  } catch (error) {
    findings = ['threw ' + error.message];
  }
  require(findings.length > 0, label + ': the check passes a page half with the property broken');
}

const regionPath = join(pageDirectory, 'web_region_host.js');
if (existsSync(regionPath)) {
  const region = read(regionPath);
  expectClean('records follow the element', recordsFollowTheElement, region);
  expectFound('records follow the element (no relayout before a record)', recordsFollowTheElement,
              broken(region, /^\s*GFRegion\.relayout\(\);\n/gm, '', 'relayout before a record'));
  expectClean('the scale is capped', scaleIsCapped, region);
  expectFound('the scale is capped (no cap)', scaleIsCapped,
              broken(region, 'maximumScale: 2,', 'maximumScale: 1000,', 'no cap'));
  expectClean('a zoom restarts once', zoomRestartsOnce, region);
  expectFound('a zoom restarts once (no debounce)', zoomRestartsOnce,
              broken(region, 'GFRegion.restartTimer = setTimeout(GFRegion.scaleChanged, GFRegion.restartDelay);',
                     'GFRegion.scaleChanged();', 'no debounce'));
  expectClean('a stopped instance takes nothing', stoppedTakesNothing, region);
  expectFound('a stopped instance takes nothing (listeners outlive the stop)', stoppedTakesNothing,
              broken(region, '{ signal: GFRegion.listening.signal }', '{}', 'listeners outlive the stop'));
  expectClean('a stopped program takes nothing', endedProgramTakesNothing, region);
  expectFound('a stopped program takes nothing (an abort only ends the turns)', endedProgramTakesNothing,
              broken(region, /GFRegion\.silence\(\);\n(\s*)throw error;/, 'GFRegion.ended = true;\n$1throw error;',
                     'an abort only ends the turns'));
} else {
  console.log('test_web_page_halves: no web_region_host.js here; its page checks are not run');
}

const threadedPath = join(pageDirectory, 'web_host.js');
if (existsSync(threadedPath)) {
  const threaded = read(threadedPath);
  expectClean('the threaded host\'s stopped program takes nothing', threadedStopTakesNothing, threaded);
  expectFound('the threaded host\'s stopped program takes nothing (listeners outlive the stop)',
              threadedStopTakesNothing,
              broken(threaded, '{ signal: GFWeb.listening.signal }', '{}', 'listeners outlive the stop'));
}

if (failures > 0) {
  console.error('test_web_page_halves: ' + failures + ' failures');
  process.exit(1);
}
console.log('test_web_page_halves: passed');

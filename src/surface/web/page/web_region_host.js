// The static web build's page half (web_region_host.hpp), an Emscripten
// --js-library. One thread, the page's: the program calls in during its
// turns, and the page posts DOM events through the gf_web_post_* exports
// (web_page_exports.cpp) and makes each turn (gf_region_turn) on its
// animation frame.
//
// Each window of the run has a canvas of its own with a WebGL2 context and
// one texture the size of the window's raster. A bound window's canvas sits
// in its element (data-gf-window="<stable id>"), filling it; any other
// window's (a popup, a menu) is placed above the page where the program
// puts it. A present uploads the damaged rectangles straight from the
// module's memory (texSubImage2D on a view of it: the memory is never
// shared and never grows, so the view is the heap itself), and the canvas
// is drawn once after the turn. The window manager's desk is the document:
// a pointer's pageX and pageY are its coordinates.
//
// The drawing scale is the device pixel ratio up to 2 (maximumScale); above
// it each canvas keeps 2 device pixels a CSS pixel and the browser enlarges
// it (bilinear), so a zoom or a denser screen never asks for a larger
// raster than 2x does in the memory that cannot grow. A change of the ratio
// (a zoom, the window moved to a screen of another density) restarts the
// program: the instance stops (stop: no more turns, its listeners and its
// windows' canvases gone, each bound one left in its element until the new
// instance's window there has drawn) and the page's starter makes a fresh
// one, with fresh memory, at the new scale (Module.gfRegionRestart; the
// module is built MODULARIZE, so each instance is a module of its own). One
// gesture's changes restart once (restartDelay after the last).

addToLibrary({
  $GFRegion__deps: ['$stringToNewUTF8', '$UTF8ToString'],
  $GFRegion: {
    windows: new Map(),
    frameRequest: 0,
    timer: 0,
    timerDue: 0,
    framesWanted: false,
    started: false,
    ended: false,
    // Why the instance ended: stop() (halted) or the program's own end
    // (quit, wait -2). One that ended by an error is neither, and a change
    // of scale still restarts it, with fresh memory.
    halted: false,
    quit: false,
    inTurn: false,
    input: null,
    cursor: 'default',
    clipboard: '',
    // A turn made inside the user's press, release or key (turnNow), and
    // the text a copy in it hands to the page's copy event.
    gesture: false,
    copied: null,
    copies: 0,
    documentSize: '',
    lastPointer: 0,
    composing: false,
    skipInput: false,
    pendingPaste: null,
    // The page and window listeners, removed together when the instance
    // stops; the scale's watch and the restart it debounces.
    listening: null,
    scaleQuery: null,
    restartTimer: 0,
    maximumScale: 2,
    restartDelay: 400,

    // The drawing scale: the device pixel ratio, at most maximumScale.
    scale() {
      const ratio = window.devicePixelRatio || 1;
      return Math.min(ratio, GFRegion.maximumScale);
    },

    // The options of every listener of the instance (the page's, the
    // window's, each canvas's and the text input's): the instance's signal,
    // so that silence removes them all. A canvas left in its element after
    // stop (gf-stale) then takes no press into the stopped program.
    listenerOptions(options) {
      if (!GFRegion.listening) return options || {};
      return Object.assign({}, options || {}, { signal: GFRegion.listening.signal });
    },

    modifiers(event) {
      return (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) | (event.altKey ? 4 : 0) | (event.metaKey ? 8 : 0);
    },

    postString(target, text) {
      const pointer = stringToNewUTF8(text);
      try {
        target(pointer);
      } finally {
        _free(pointer);
      }
    },

    // The document's box in CSS pixels: the desk's extent.
    documentBox() {
      const root = document.documentElement;
      return [Math.max(1, root.scrollWidth, root.clientWidth), Math.max(1, root.scrollHeight, root.clientHeight)];
    },

    // An element's box in document CSS pixels.
    elementBox(element) {
      const box = element.getBoundingClientRect();
      return [box.left + window.scrollX, box.top + window.scrollY, box.width, box.height];
    },

    // Makes a turn on the next animation frame (once, however often asked).
    wake() {
      if (GFRegion.ended || !GFRegion.started || GFRegion.frameRequest) return;
      GFRegion.frameRequest = requestAnimationFrame(GFRegion.frame);
    },

    // A turn now, inside the event that asked for it: what the program does
    // for a press, a release or a key, a copy to the clipboard above all,
    // then happens within the user's gesture, which browsers require for it.
    turnNow() {
      if (GFRegion.ended || !GFRegion.started || GFRegion.inTurn) return;
      if (GFRegion.frameRequest) {
        cancelAnimationFrame(GFRegion.frameRequest);
        GFRegion.frameRequest = 0;
      }
      GFRegion.gesture = true;
      try {
        GFRegion.frame(performance.now());
      } finally {
        GFRegion.gesture = false;
      }
    },

    frame(time) {
      GFRegion.frameRequest = 0;
      if (GFRegion.ended) return;
      if (GFRegion.framesWanted) _gf_web_post_frame(time);
      GFRegion.inTurn = true;
      let wait = -1;
      try {
        wait = _gf_region_turn();
      } catch (error) {
        // The program stopped (an abort, a fail-fast): no more turns, and
        // no more records into it.
        GFRegion.silence();
        throw error;
      } finally {
        GFRegion.inTurn = false;
      }
      GFRegion.drawDirty();
      if (wait === -2) {
        GFRegion.quit = true;
        GFRegion.silence();
        return;
      }
      if (wait === 0 || GFRegion.framesWanted) {
        GFRegion.wake();
      } else if (wait > 0) {
        const due = performance.now() + wait;
        if (!GFRegion.timer || due < GFRegion.timerDue) {
          clearTimeout(GFRegion.timer);
          GFRegion.timerDue = due;
          GFRegion.timer = setTimeout(() => {
            GFRegion.timer = 0;
            GFRegion.wake();
          }, wait);
        }
      }
    },

    compile(gl, type, source) {
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      return shader;
    },

    // The window's WebGL2 context: one full-canvas quad that samples the
    // texture, whose bytes are the raster's B, G, R, A read back swizzled.
    setUpGl(entry) {
      // Alpha on every canvas: a window may be transparent over the page
      // (its raster blended); an opaque one draws alpha 1 (u_opaque).
      const gl = entry.canvas.getContext('webgl2', {
        alpha: true, premultipliedAlpha: true, antialias: false, depth: false, stencil: false,
        preserveDrawingBuffer: false,
      });
      if (!gl) throw new Error('GUI.Forms needs WebGL2');
      const vertex = GFRegion.compile(gl, gl.VERTEX_SHADER, `#version 300 es
        in vec2 a_unit;
        out vec2 v_uv;
        void main() {
          gl_Position = vec4(a_unit.x * 2.0 - 1.0, 1.0 - a_unit.y * 2.0, 0.0, 1.0);
          v_uv = a_unit;
        }`);
      const fragment = GFRegion.compile(gl, gl.FRAGMENT_SHADER, `#version 300 es
        precision mediump float;
        uniform sampler2D u_texture;
        uniform int u_opaque;
        in vec2 v_uv;
        out vec4 colour;
        void main() {
          vec4 texel = texture(u_texture, v_uv).bgra;
          if (u_opaque == 1) texel.a = 1.0;
          colour = texel;
        }`);
      const program = gl.createProgram();
      gl.attachShader(program, vertex);
      gl.attachShader(program, fragment);
      gl.bindAttribLocation(program, 0, 'a_unit');
      gl.linkProgram(program);
      if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
      const buffer = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([0, 0, 1, 0, 0, 1, 1, 1]), gl.STATIC_DRAW);
      gl.enableVertexAttribArray(0);
      gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
      gl.useProgram(program);
      gl.uniform1i(gl.getUniformLocation(program, 'u_texture'), 0);
      entry.opaqueUniform = gl.getUniformLocation(program, 'u_opaque');
      gl.pixelStorei(gl.UNPACK_ALIGNMENT, 4);
      entry.gl = gl;
      entry.texture = null;
      entry.textureWidth = 0;
      entry.textureHeight = 0;
    },

    // A canvas for window `id`: in `element` when bound, else above the page.
    makeWindow(id, element) {
      const canvas = document.createElement('canvas');
      canvas.className = 'gf-window';
      canvas.style.display = 'none';
      canvas.style.touchAction = element && element.hasAttribute('data-gf-wheel') ? 'none' : 'pan-x pan-y';
      if (element) {
        canvas.style.position = 'absolute';
        canvas.style.left = '0';
        canvas.style.top = '0';
        canvas.style.width = '100%';
        canvas.style.height = '100%';
        element.append(canvas);
      } else {
        canvas.style.position = 'absolute';
        canvas.style.zIndex = '2147483000';
        document.body.append(canvas);
      }
      const entry = { id: id, canvas: canvas, element: element, bound: !!element, area: '', shown: false,
                      dirty: false, live: false, blended: false, gl: null };
      GFRegion.setUpGl(entry);
      canvas.addEventListener('webglcontextlost', (event) => {
        event.preventDefault();
        entry.gl = null;
      }, GFRegion.listenerOptions());
      canvas.addEventListener('webglcontextrestored', () => {
        GFRegion.setUpGl(entry);
        // The whole window again: its area as a new region record.
        if (entry.bound) GFRegion.postArea(entry, true);
      }, GFRegion.listenerOptions());
      GFRegion.listen(entry);
      GFRegion.windows.set(id, entry);
      return entry;
    },

    // A pointer record, after the boxes of any element that moved: an
    // element can move without the document or itself changing size (a
    // section above it laid out again, a font arriving), which no observer
    // reports, and the program maps the pointer through the box it was last
    // given. Posted first, so the record lands on the window as it is drawn.
    pointer(action, event) {
      GFRegion.relayout();
      GFRegion.lastPointer = event.pointerId;
      _gf_web_post_pointer(action, event.pageX, event.pageY, event.button, event.pointerId,
                           GFRegion.modifiers(event), event.timeStamp);
    },

    listen(entry) {
      const canvas = entry.canvas;
      canvas.addEventListener('pointerdown', (event) => {
        // The text input waits at the press until the program places it at
        // a caret, so that focusing and typing never scroll the page.
        if (GFRegion.input && GFRegion.input.getAttribute('inputmode') !== 'text') {
          GFRegion.input.style.left = event.pageX + 'px';
          GFRegion.input.style.top = event.pageY + 'px';
        }
        GFRegion.focusInput();
        try {
          canvas.setPointerCapture(event.pointerId);
        } catch (error) {
        }
        GFRegion.pointer(1, event);
        event.preventDefault();
        GFRegion.turnNow();
      }, GFRegion.listenerOptions());
      canvas.addEventListener('pointermove', (event) => GFRegion.pointer(0, event), GFRegion.listenerOptions());
      canvas.addEventListener('pointerup', (event) => {
        GFRegion.pointer(2, event);
        GFRegion.turnNow();
      }, GFRegion.listenerOptions());
      canvas.addEventListener('pointercancel', (event) => GFRegion.pointer(5, event), GFRegion.listenerOptions());
      canvas.addEventListener('pointerenter', (event) => GFRegion.pointer(3, event), GFRegion.listenerOptions());
      canvas.addEventListener('pointerleave', (event) => GFRegion.pointer(4, event), GFRegion.listenerOptions());
      canvas.addEventListener('contextmenu', (event) => event.preventDefault(), GFRegion.listenerOptions());
      // A window takes the wheel only where its element asks for it
      // (data-gf-wheel); elsewhere the page scrolls.
      const wheel = !entry.bound || entry.element.hasAttribute('data-gf-wheel');
      if (wheel) {
        canvas.addEventListener('wheel', (event) => {
          GFRegion.relayout();
          _gf_web_post_wheel(event.pageX, event.pageY, event.deltaX, event.deltaY, event.deltaMode,
                             GFRegion.modifiers(event));
          event.preventDefault();
        }, GFRegion.listenerOptions({ passive: false }));
      }
    },

    // The bound window's element box, posted when it changed (or `force`).
    postArea(entry, force) {
      if (!entry.bound) return;
      const box = GFRegion.elementBox(entry.element);
      const key = box.join(',');
      if (!force && key === entry.area) return;
      entry.area = key;
      _gf_region_post_area(entry.id, box[0], box[1], box[2], box[3]);
    },

    postDocument(force) {
      const size = GFRegion.documentBox();
      const key = size.join(',') + ',' + GFRegion.scale();
      if (!force && key === GFRegion.documentSize) return;
      GFRegion.documentSize = key;
      _gf_web_post_resize(size[0], size[1], GFRegion.scale());
    },

    // Layout moved: the document's size, then every bound window's box.
    relayout() {
      GFRegion.postDocument(false);
      for (const entry of GFRegion.windows.values()) GFRegion.postArea(entry, false);
    },

    // Watches the device pixel ratio at its present value, again after each
    // change (a query matches one ratio). A change restarts the program once
    // the gesture's changes stop; a page whose starter cannot restart it
    // (no Module.gfRegionRestart) has the instance lay out again at the new
    // scale instead.
    watchScale() {
      if (GFRegion.halted || GFRegion.quit) return;
      const query = window.matchMedia('(resolution: ' + (window.devicePixelRatio || 1) + 'dppx)');
      GFRegion.scaleQuery = query;
      query.addEventListener('change', () => {
        if (GFRegion.scaleQuery !== query) return;
        GFRegion.watchScale();
        clearTimeout(GFRegion.restartTimer);
        GFRegion.restartTimer = setTimeout(GFRegion.scaleChanged, GFRegion.restartDelay);
      }, GFRegion.listenerOptions({ once: true }));
    },

    scaleChanged() {
      GFRegion.restartTimer = 0;
      if (GFRegion.halted || GFRegion.quit) return;
      if (GFRegion.inTurn) {
        GFRegion.restartTimer = setTimeout(GFRegion.scaleChanged, 0);
        return;
      }
      const restart = Module['gfRegionRestart'];
      if (typeof restart !== 'function') {
        GFRegion.relayout();
        return;
      }
      GFRegion.stop();
      restart();
    },

    // Ends what reaches the program: no turn, timer, frame request,
    // listener or observer of the instance runs again. The program's
    // windows stay as drawn. A program that stopped (an abort, a fail-fast,
    // the end of its run) and an instance that stops for a restart both end
    // here, so neither takes a record after it.
    silence() {
      GFRegion.ended = true;
      GFRegion.halted = true;
      if (GFRegion.frameRequest) cancelAnimationFrame(GFRegion.frameRequest);
      GFRegion.frameRequest = 0;
      clearTimeout(GFRegion.timer);
      GFRegion.timer = 0;
      clearTimeout(GFRegion.restartTimer);
      GFRegion.restartTimer = 0;
      if (GFRegion.pendingPaste) clearTimeout(GFRegion.pendingPaste.timer);
      GFRegion.pendingPaste = null;
      GFRegion.scaleQuery = null;
      if (GFRegion.listening) GFRegion.listening.abort();
      if (GFRegion.observer) GFRegion.observer.disconnect();
    },

    // Ends this instance: no more turns, no listener of the instance's
    // (silence), the input element gone, and each window's canvas gone too,
    // except a bound window's, which stays in its element, as drawn, until
    // the next instance's window there has drawn (reveal) or staleLimit
    // passes. Nothing of the program runs after it.
    stop() {
      GFRegion.silence();
      if (GFRegion.input) {
        GFRegion.input.remove();
        GFRegion.input = null;
      }
      for (const entry of GFRegion.windows.values()) {
        if (entry.bound && entry.live && entry.canvas.style.display !== 'none') {
          entry.canvas.classList.add('gf-stale');
          // Its listeners went with the instance's signal; a press on it
          // reaches what is beneath it (the next instance's canvas).
          entry.canvas.style.pointerEvents = 'none';
          // No timer here: a callback of this instance's would hold its
          // module, and with it its memory, until it ran. The next
          // instance times the canvas (expireStale).
        } else {
          GFRegion.dropCanvas(entry.canvas);
        }
      }
      GFRegion.windows.clear();
    },

    staleLimit: 10000,

    // The last instance's canvases (stop), each shown until this
    // instance's window in its element draws (reveal) or staleLimit
    // passes: timed by the instance that lives on, so nothing of the
    // stopped one holds its module meanwhile.
    expireStale() {
      const stale = Array.from(document.querySelectorAll('canvas.gf-window.gf-stale'));
      if (!stale.length) return;
      setTimeout(() => {
        for (const canvas of stale) {
          if (!canvas.isConnected) continue;
          const element = canvas.parentElement;
          GFRegion.dropCanvas(canvas);
          // No new window drew here: the element's fallback shows again.
          if (element && !element.querySelector('canvas.gf-window:not(.gf-stale)')) {
            element.classList.remove('gf-live');
            for (const child of element.children) child.style.visibility = '';
          }
        }
      }, GFRegion.staleLimit);
    },

    // A canvas out of the page, its context released at once (a page has
    // only so many WebGL contexts).
    dropCanvas(canvas) {
      const gl = canvas.getContext('webgl2');
      const lose = gl ? gl.getExtension('WEBGL_lose_context') : null;
      if (lose) lose.loseContext();
      canvas.remove();
    },

    focusInput() {
      if (GFRegion.input && document.activeElement !== GFRegion.input) GFRegion.input.focus({ preventScroll: true });
    },

    // Keys the browser keeps: printable text goes on to the input element
    // (its input event carries the text), copy, cut and paste reach their
    // clipboard events, and Tab moves the page's focus. Every other key is
    // the program's.
    browserKeeps(event) {
      const command = event.ctrlKey || event.metaKey;
      if (command && !event.altKey && (event.code === 'KeyC' || event.code === 'KeyX' || event.code === 'KeyV'))
        return true;
      return !command && !event.altKey && event.key.length === 1;
    },

    postKey(down, event) {
      const code = stringToNewUTF8(event.code || '');
      try {
        _gf_web_post_key(down ? 1 : 0, event.repeat ? 1 : 0, code, GFRegion.modifiers(event));
      } finally {
        _free(code);
      }
    },

    flushPaste() {
      const pending = GFRegion.pendingPaste;
      if (!pending) return;
      GFRegion.pendingPaste = null;
      clearTimeout(pending.timer);
      GFRegion.postKey(true, pending.event);
    },

    // The page's one keyboard target, a hidden text box placed at the caret.
    makeInput() {
      const input = document.createElement('textarea');
      input.className = 'gf-input';
      input.setAttribute('autocomplete', 'off');
      input.setAttribute('autocapitalize', 'off');
      input.setAttribute('spellcheck', 'false');
      input.setAttribute('aria-label', 'GUI.Forms');
      input.setAttribute('aria-readonly', 'true');
      input.style.cssText = 'position:absolute;left:0;top:0;width:1px;height:1px;opacity:0;padding:0;border:0;' +
                            'resize:none;overflow:hidden;white-space:pre;z-index:-1;';
      document.body.append(input);
      GFRegion.input = input;
      input.addEventListener('keydown', (event) => {
        if (event.isComposing || event.keyCode === 229) return;
        GFRegion.skipInput = false;
        const command = event.ctrlKey || event.metaKey;
        if (command && event.code === 'KeyV' && !event.altKey) {
          GFRegion.flushPaste();
          GFRegion.pendingPaste = { event: event, timer: setTimeout(GFRegion.flushPaste, 50) };
          return;
        }
        GFRegion.postKey(true, event);
        if (!command) {
          if (!GFRegion.browserKeeps(event)) event.preventDefault();
          return;
        }
        // A command key's turn runs now: a copy it makes is the page's
        // copy of this key, and the browser's own then has nothing to do.
        const copies = GFRegion.copies;
        GFRegion.turnNow();
        if (GFRegion.copies !== copies || !GFRegion.browserKeeps(event)) event.preventDefault();
      }, GFRegion.listenerOptions());
      input.addEventListener('keyup', (event) => {
        if (event.isComposing || event.keyCode === 229) return;
        GFRegion.flushPaste();
        GFRegion.postKey(false, event);
        if (!GFRegion.browserKeeps(event)) event.preventDefault();
      }, GFRegion.listenerOptions());
      input.addEventListener('input', (event) => {
        if (event.isComposing || GFRegion.composing) return;
        const text = input.value;
        input.value = '';
        if (GFRegion.skipInput) {
          GFRegion.skipInput = false;
          return;
        }
        if (text !== '') GFRegion.postString((pointer) => _gf_web_post_text(pointer, 0), text);
      }, GFRegion.listenerOptions());
      input.addEventListener('compositionstart', () => { GFRegion.composing = true; }, GFRegion.listenerOptions());
      input.addEventListener('compositionupdate', (event) => {
        GFRegion.postString((pointer) => _gf_web_post_text(pointer, 1), event.data || '');
      }, GFRegion.listenerOptions());
      input.addEventListener('compositionend', (event) => {
        GFRegion.composing = false;
        GFRegion.skipInput = true;
        input.value = '';
        const text = event.data || '';
        GFRegion.postString((pointer) => _gf_web_post_text(pointer, text === '' ? 1 : 0), text);
      }, GFRegion.listenerOptions());
      input.addEventListener('copy', (event) => event.preventDefault(), GFRegion.listenerOptions());
      // The page's copy made for the program (gf_region_js_write_clipboard),
      // wherever the focus is.
      document.addEventListener('copy', (event) => {
        if (GFRegion.copied === null) return;
        if (event.clipboardData) event.clipboardData.setData('text/plain', GFRegion.copied);
        GFRegion.copied = null;
        event.preventDefault();
        event.stopImmediatePropagation();
      }, GFRegion.listenerOptions({ capture: true }));
      input.addEventListener('cut', (event) => event.preventDefault(), GFRegion.listenerOptions());
      input.addEventListener('paste', (event) => {
        const text = event.clipboardData ? event.clipboardData.getData('text/plain') : '';
        GFRegion.clipboard = text;
        GFRegion.postString(_gf_web_post_clipboard, text);
        GFRegion.flushPaste();
        event.preventDefault();
      }, GFRegion.listenerOptions());
      input.addEventListener('focus', () => _gf_web_post_focus(1), GFRegion.listenerOptions());
      input.addEventListener('blur', () => _gf_web_post_focus(0), GFRegion.listenerOptions());
    },

    // Uploads one rectangle of the raster at `pixels` into the texture.
    upload(gl, pixels, rowBytes, left, top, right, bottom) {
      const width = right - left;
      const height = bottom - top;
      if (width <= 0 || height <= 0) return;
      gl.pixelStorei(gl.UNPACK_ROW_LENGTH, rowBytes >> 2);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, left, top, width, height, gl.RGBA, gl.UNSIGNED_BYTE, HEAPU8,
                       pixels + top * rowBytes + left * 4);
      gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
    },

    // The first frame is in: the window shows, and its element's fallback
    // content steps aside. An element the page holds (data-gf-hold) keeps
    // its fallback until the program releases it (release).
    reveal(entry) {
      if (!entry.live) return;
      if (entry.element && entry.element.hasAttribute('data-gf-hold')) return;
      if (entry.shown) entry.canvas.style.display = 'block';
      if (entry.element) {
        // The last instance's canvas, kept here until this one drew.
        for (const stale of entry.element.querySelectorAll('canvas.gf-stale')) GFRegion.dropCanvas(stale);
        entry.element.classList.add('gf-live');
        for (const child of entry.element.children) {
          if (child !== entry.canvas) child.style.visibility = 'hidden';
        }
      }
    },

    release(stableId) {
      for (const entry of GFRegion.windows.values()) {
        if (!entry.element || entry.element.getAttribute('data-gf-window') !== stableId) continue;
        entry.element.removeAttribute('data-gf-hold');
        GFRegion.reveal(entry);
      }
    },

    // Every canvas a turn uploaded to, drawn once.
    drawDirty() {
      for (const entry of GFRegion.windows.values()) {
        if (!entry.dirty || !entry.gl) continue;
        entry.dirty = false;
        const gl = entry.gl;
        gl.viewport(0, 0, entry.canvas.width, entry.canvas.height);
        gl.uniform1i(entry.opaqueUniform, entry.blended ? 0 : 1);
        if (entry.blended) {
          gl.clearColor(0, 0, 0, 0);
          gl.clear(gl.COLOR_BUFFER_BIT);
        }
        gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
        if (!entry.live) {
          entry.live = true;
          GFRegion.reveal(entry);
        }
      }
    },
  },

  gf_region_js_start__deps: ['$GFRegion'],
  gf_region_js_start: (width, height, scale) => {
    GFRegion.listening = new AbortController();
    GFRegion.expireStale();
    GFRegion.makeInput();
    // The program's release of a held element (data-gf-hold).
    Module['gfRegionRelease'] = (stableId) => GFRegion.release(stableId);
    const size = GFRegion.documentBox();
    GFRegion.documentSize = size.join(',') + ',' + GFRegion.scale();
    HEAPF64[width >> 3] = size[0];
    HEAPF64[height >> 3] = size[1];
    HEAPF64[scale >> 3] = GFRegion.scale();
    if (typeof ResizeObserver !== 'undefined') {
      GFRegion.observer = new ResizeObserver(() => GFRegion.relayout());
      GFRegion.observer.observe(document.documentElement);
    }
    window.addEventListener('resize', () => GFRegion.relayout(), GFRegion.listenerOptions());
    GFRegion.watchScale();
    document.addEventListener('visibilitychange', () => {
      _gf_web_post_visibility(document.hidden ? 1 : 0);
      if (!document.hidden) GFRegion.wake();
    }, GFRegion.listenerOptions());
    window.addEventListener('languagechange', () => _gf_web_post_locale(), GFRegion.listenerOptions());
  },

  gf_region_js_bind__deps: ['$GFRegion', '$UTF8ToString'],
  gf_region_js_bind: (stableId, id, x, y, width, height) => {
    const name = UTF8ToString(stableId);
    let element = null;
    for (const candidate of document.querySelectorAll('[data-gf-window]')) {
      if (candidate.getAttribute('data-gf-window') === name) {
        element = candidate;
        break;
      }
    }
    if (!element) return 0;
    if (getComputedStyle(element).position === 'static') element.style.position = 'relative';
    const entry = GFRegion.makeWindow(id, element);
    const box = GFRegion.elementBox(element);
    entry.area = box.join(',');
    if (GFRegion.observer) GFRegion.observer.observe(element);
    HEAPF64[x >> 3] = box[0];
    HEAPF64[y >> 3] = box[1];
    HEAPF64[width >> 3] = box[2];
    HEAPF64[height >> 3] = box[3];
    return 1;
  },

  gf_region_js_place__deps: ['$GFRegion'],
  gf_region_js_place: (id, x, y, width, height, shown) => {
    let entry = GFRegion.windows.get(id);
    if (!entry) {
      if (!shown) return;
      entry = GFRegion.makeWindow(id, null);
    }
    entry.shown = !!shown;
    if (!entry.bound) {
      entry.canvas.style.left = x + 'px';
      entry.canvas.style.top = y + 'px';
      entry.canvas.style.width = width + 'px';
      entry.canvas.style.height = height + 'px';
    }
    const held = entry.element && entry.element.hasAttribute('data-gf-hold');
    entry.canvas.style.display = shown && entry.live && !held ? 'block' : 'none';
  },

  gf_region_js_present__deps: ['$GFRegion'],
  gf_region_js_present: (id, pixels, rowBytes, width, height, rects, count, blended) => {
    const entry = GFRegion.windows.get(id);
    if (!entry || !entry.gl) return 0;
    const gl = entry.gl;
    const canvas = entry.canvas;
    if (canvas.width !== width || canvas.height !== height) {
      canvas.width = width;
      canvas.height = height;
    }
    if (!entry.texture || entry.textureWidth !== width || entry.textureHeight !== height) {
      if (entry.texture) gl.deleteTexture(entry.texture);
      const texture = gl.createTexture();
      gl.bindTexture(gl.TEXTURE_2D, texture);
      gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, width, height);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      entry.texture = texture;
      entry.textureWidth = width;
      entry.textureHeight = height;
    }
    gl.bindTexture(gl.TEXTURE_2D, entry.texture);
    const words = rects >> 2;
    for (let index = 0; index < count; ++index) {
      const at = words + index * 4;
      GFRegion.upload(gl, pixels, rowBytes, HEAP32[at], HEAP32[at + 1], HEAP32[at + 2], HEAP32[at + 3]);
    }
    entry.blended = !!blended;
    entry.dirty = true;
    return 1;
  },

  gf_region_js_want_frames__deps: ['$GFRegion'],
  gf_region_js_want_frames: (wanted) => {
    GFRegion.framesWanted = !!wanted;
    if (wanted) GFRegion.wake();
  },

  gf_region_js_wake__deps: ['$GFRegion'],
  gf_region_js_wake: () => GFRegion.wake(),

  gf_region_js_started__deps: ['$GFRegion'],
  gf_region_js_started: () => {
    GFRegion.started = true;
    // Layout may have moved while the windows opened.
    GFRegion.relayout();
    GFRegion.wake();
  },

  gf_region_js_set_cursor__deps: ['$GFRegion'],
  gf_region_js_set_cursor: (kind) => {
    // gui_forms::CursorKind, in order.
    const names = ['default', 'text', 'pointer', 'crosshair', 'ew-resize', 'ns-resize', 'wait', 'not-allowed',
                   'nwse-resize', 'nesw-resize'];
    const name = names[kind] || 'default';
    if (GFRegion.cursor === name) return;
    GFRegion.cursor = name;
    for (const entry of GFRegion.windows.values()) entry.canvas.style.cursor = name;
  },

  gf_region_js_write_clipboard__deps: ['$GFRegion', '$UTF8ToString'],
  gf_region_js_write_clipboard: (text) => {
    const value = UTF8ToString(text);
    GFRegion.clipboard = value;
    GFRegion.copies++;
    // Inside the user's gesture the page's own copy command, which every
    // browser allows there; the copy event listener gives it the text. It
    // copies only from a selection, which the input holds for it.
    const input = GFRegion.input;
    if (GFRegion.gesture && input && document.execCommand) {
      GFRegion.copied = value;
      if (document.activeElement !== input) input.focus({ preventScroll: true });
      input.value = value;
      input.select();
      let copied = false;
      try {
        copied = document.execCommand('copy');
      } catch (error) {
      }
      input.value = '';
      const taken = GFRegion.copied === null;
      GFRegion.copied = null;
      if (copied && taken) return;
    }
    // Elsewhere, or where the command was refused, the asynchronous
    // clipboard, which a browser may refuse outside a gesture.
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(value).catch((error) => {
        console.warn('GUI.Forms: the browser refused the clipboard write; the copy stays within the page', error);
      });
    }
  },

  gf_region_js_place_input__deps: ['$GFRegion'],
  gf_region_js_place_input: (x, y, width, height, editing) => {
    const input = GFRegion.input;
    if (!input) return;
    // No caret: the input stays where it is (at the last press).
    if (!editing) {
      input.setAttribute('inputmode', 'none');
      input.setAttribute('aria-readonly', 'true');
      return;
    }
    input.style.left = x + 'px';
    input.style.top = y + 'px';
    input.style.height = Math.max(1, height) + 'px';
    input.setAttribute('inputmode', editing ? 'text' : 'none');
    input.setAttribute('aria-readonly', editing ? 'false' : 'true');
  },

  gf_region_js_open_url__deps: ['$UTF8ToString'],
  gf_region_js_open_url: (url, sameView) => {
    const address = UTF8ToString(url);
    try {
      if (sameView) {
        window.location.assign(address);
        return 1;
      }
      window.open(address, '_blank', 'noopener');
      return 1;
    } catch (error) {
      return 0;
    }
  },

  gf_web_js_locale__deps: ['$stringToUTF8'],
  gf_web_js_locale: (buffer, capacity) => {
    try {
      const languages = (navigator.languages && navigator.languages.length)
        ? Array.from(navigator.languages) : (navigator.language ? [navigator.language] : []);
      let decimal = '';
      let group = '';
      try {
        const parts = new Intl.NumberFormat(languages.length ? languages : undefined).formatToParts(1234567.5);
        for (const part of parts) {
          if (part.type === 'decimal') decimal = part.value;
          if (part.type === 'group' && group === '') group = part.value;
        }
      } catch (error) { /* the defaults stand */ }
      let region = '';
      let firstDay = '';
      try {
        if (languages.length && typeof Intl.Locale === 'function') {
          const locale = new Intl.Locale(languages[0]);
          const full = typeof locale.maximize === 'function' ? locale.maximize() : locale;
          region = full.region || '';
          const week = typeof locale.getWeekInfo === 'function' ? locale.getWeekInfo() : locale.weekInfo;
          if (week && week.firstDay) firstDay = String(week.firstDay);
        }
      } catch (error) { /* unknown */ }
      const text = [languages.join(','), decimal, group, region, firstDay].join('\n');
      return stringToUTF8(text, buffer, capacity);
    } catch (error) {
      return 0;
    }
  },
});

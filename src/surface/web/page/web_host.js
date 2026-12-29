// The browser host's page half (Emscripten --js-library; the program half
// is src/surface/web/application/web_host.cpp, over the neutral rules in
// src/host/web). Most of it runs on the browser's main thread: the
// program's calls (gf_web_js_*) are proxied to it, "sync" ones blocking the
// program's thread until they return. The page posts what happens back
// through the gf_web_post_* exports (web_page_exports.cpp).
//
// Presentation is WebGL2 only (owner, 2026-10-27 and 2026-11-15): GUI.Forms'
// window manager composes every window into one surface on the CPU, and the
// page half keeps one texture of it, uploads the damaged rectangles
// (premultiplied BGRA bytes, uploaded as RGBA and swizzled in the shader)
// and draws it over the canvas. Who does that is the present record's
// variant (web_present.hpp, whose offsets are repeated below), chosen once
// at the start by the page's features (pageVariant): the presenter, a
// thread of the program's own that owns the canvas as an OffscreenCanvas
// and never blocks (presenterStart and what follows it run there), or the
// main thread where there is no OffscreenCanvas.

addToLibrary({
  $GFWeb__deps: ['$FS', '$IDBFS', '$PThread', '$stringToNewUTF8', '$UTF8ToString', 'pthread_self'],
  $GFWeb: {
    canvas: null,
    gl: null,
    program: null,
    uniforms: null,
    texture: null,
    textureWidth: 0,
    textureHeight: 0,
    lastPointer: 1,
    // The present record's address in the module's memory.
    frame: 0,
    // Who presents (WebPresentVariant): this thread's copy of the record's.
    variant: 0,
    presentScheduled: false,
    framesWanted: false,
    // On the presenter: this thread presents; an upload awaits its draw
    // (dirty), since when (undrawnSince, the oldest present's handover);
    // an animation frame is asked for; one frame is owed to a page that
    // became visible; the context is lost; the display count last drawn on
    // and whether the page was asked for a frame (page-paced).
    presenting: false,
    dirty: false,
    undrawnSince: 0,
    frameRequested: false,
    tickWanted: false,
    lost: false,
    lastDisplay: 0,
    tickAsked: false,
    // The oldest present uploaded and not yet drawn (its sequence number).
    undrawnSeq: 0,
    // On the page: the presenter's worker, the bitmaprenderer context and
    // the newest bitmap not yet shown (WebPresentVariant::bitmap).
    presenterWorker: null,
    bitmapContext: null,
    nextBitmap: null,
    loseContext: null,
    uploadChecked: false,
    input: null,
    composing: false,
    skipInput: false,
    pendingPaste: null,
    // The page's listeners of the program's records, removed together when
    // the program stops (silence), the canvas's resize watch, and whether
    // it stopped.
    listening: null,
    observer: null,
    ended: false,
    clipboard: '',
    cursor: 'default',
    cursorHidden: false,
    saves: new Map(),
    // The persisted mounts' flush (persistSoon).
    persistTimer: 0,
    persisting: false,
    persistAgain: false,
    scratch: null,
    copyUploads: false,
    // web_present.hpp offsets (bytes): the move count's, the rectangles'
    // and the moves' (after maximum_rects, damage_rectangle_ceiling: 256
    // rectangles of 16 bytes).
    MOVE_COUNT: 24,
    RECTS: 32,
    MOVES: 32 + 256 * 16,
    // The presenter's words (after maximum_moves, 8 moves of 24 bytes).
    DOORBELL: 4320,
    PUBLISHED: 4324,
    CONSUMED: 4328,
    FRAMES_WANTED: 4332,
    DISPLAY_COUNT: 4336,
    VARIANT: 4340,
    WAKE: 4344,
    PRESENTER_THREAD: 4348,
    PUBLISHED_AT: 4352,
    DISPLAY_TIME: 4360,
    STATS: 4368,
    RELEASED_AT: 4624,
    FRAMES: 4640,
    // The frame-record ring (web_present.hpp WebFrameField).
    FRAME_ENTRIES: 64,
    FRAME_FIELDS: 40,
    FRAME_UPLOAD_MS: 18,
    FRAME_RELEASED_AT: 19,
    FRAME_DRAWN_AT: 20,
    FRAME_UPLOADED_PIXELS: 21,
    // WebPresentVariant.
    PRESENTER: 1,
    PAGE_PACED: 2,
    BITMAP: 3,
    LEGACY: 4,
    // The stats' slots (installTestHooks names them).
    STAT_UPLOADS: 0,
    STAT_UPLOAD_MS: 1,
    STAT_UPLOAD_MAX: 2,
    STAT_RELEASE_MS: 3,
    STAT_RELEASE_MAX: 4,
    STAT_DRAWS: 5,
    STAT_DRAW_MS: 6,
    STAT_DRAW_MAX: 7,
    STAT_LATENCY_MS: 8,
    STAT_LATENCY_MAX: 9,
    STAT_TICKS: 10,
    STAT_FRAME_RECORDS: 11,
    STAT_UPLOAD_PIXELS: 12,
    STAT_SHOWS: 13,
    STAT_SHOW_MS: 14,
    STAT_DROPPED: 15,
    STAT_LOSSES: 16,
    STAT_TICK_MS: 17,
    STAT_MOVES: 18,
    STAT_COMMIT_MS: 19,
    // The moves' scratch texture and the two framebuffers that blit
    // through it (applyMove).
    moveTexture: null,
    moveWidth: 0,
    moveHeight: 0,
    readFramebuffer: null,
    drawFramebuffer: null,

    // gui_forms::Modifier bits: shift 1, control 2, alt 4, meta 8.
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

    position(event) {
      const box = GFWeb.canvas.getBoundingClientRect();
      return [event.clientX - box.left, event.clientY - box.top];
    },

    // A file name the program's file system takes: no separators, no line
    // breaks (paths are posted one per line).
    safeName(name) {
      let cleaned = String(name).replace(/[\/\\\n\r\0]/g, '_');
      if (cleaned === '' || cleaned === '.' || cleaned === '..') cleaned = 'file';
      return cleaned;
    },

    postDialog(request, outcome, paths, text) {
      const joined = stringToNewUTF8(paths.join('\n'));
      const value = stringToNewUTF8(text || '');
      try {
        _gf_web_post_dialog(request, outcome, joined, value);
      } finally {
        _free(joined);
        _free(value);
      }
    },

    // Past this many candidate names a file is refused (writeFiles throws).
    nameAttempts: 1000,

    // The first path under `directory` for `name` that `exists` does not
    // claim: the name itself, then 1-name, 2-name, ... The prefix counts
    // attempts, not the file's place in its batch, so every candidate is
    // new and the search ends. Null past nameAttempts candidates.
    freeName(directory, name, exists) {
      const safe = GFWeb.safeName(name);
      let path = directory + '/' + safe;
      for (let attempt = 1; exists(path); ++attempt) {
        if (attempt > GFWeb.nameAttempts) return null;
        path = directory + '/' + attempt + '-' + safe;
      }
      return path;
    },

    // Writes `files` (File objects) under `directory` and returns their
    // paths. Throws when a file finds no free name (freeName).
    async writeFiles(files, directory) {
      FS.mkdirTree(directory);
      const paths = [];
      const exists = (path) => FS.analyzePath(path).exists;
      for (let index = 0; index < files.length; ++index) {
        const file = files[index];
        const bytes = new Uint8Array(await file.arrayBuffer());
        const path = GFWeb.freeName(directory, file.name, exists);
        if (path === null) {
          throw new Error('no free name for ' + file.name + ' in ' + directory + ' after ' +
                          GFWeb.nameAttempts + ' attempts');
        }
        FS.writeFile(path, bytes);
        paths.push(path);
      }
      return paths;
    },

    // A browser chooser needs a recent user gesture on the page. When the
    // gesture that asked for it has lapsed, a small prompt asks for one.
    withActivation(label, start, cancel) {
      const activation = navigator.userActivation;
      if (!activation || activation.isActive) {
        start();
        return;
      }
      const prompt = document.createElement('div');
      prompt.className = 'gui-forms-prompt';
      const go = document.createElement('button');
      go.textContent = label;
      const stop = document.createElement('button');
      stop.textContent = 'Cancel';
      prompt.append(go, stop);
      go.addEventListener('click', () => { prompt.remove(); start(); });
      stop.addEventListener('click', () => { prompt.remove(); cancel(); });
      (GFWeb.canvas.parentElement || document.body).append(prompt);
      go.focus();
    },

    // A saved file reached the page: the chosen file handle where the
    // browser has a save chooser, else a download.
    async finishSave(path) {
      const save = GFWeb.saves.get(path);
      if (!save) return;
      GFWeb.saves.delete(path);
      let bytes;
      try {
        bytes = FS.readFile(path);
      } catch (error) {
        console.error('GUI.Forms: the saved file ' + path + ' cannot be read', error);
        return;
      }
      try {
        if (save.handle) {
          const writable = await save.handle.createWritable();
          await writable.write(bytes);
          await writable.close();
        } else {
          const url = URL.createObjectURL(new Blob([bytes]));
          const link = document.createElement('a');
          link.href = url;
          link.download = save.name;
          document.body.append(link);
          link.click();
          link.remove();
          setTimeout(() => URL.revokeObjectURL(url), 60000);
        }
      } catch (error) {
        console.error('GUI.Forms: saving ' + save.name + ' failed', error);
      }
      try {
        FS.unlink(path);
      } catch (error) {
      }
    },

    // Whether `path` lies in a mount kept in IndexedDB (IDBFS: the page's
    // persisted home directory, page.json's "persist"); false for a path
    // that does not resolve.
    persisted(path) {
      try {
        const node = FS.lookupPath(path, { follow: false }).node;
        return node.mount.type === IDBFS;
      } catch (error) {
        return false;
      }
    },

    // A change in a persisted mount reaches IndexedDB: one FS.syncfs, after
    // the program's current file call returns (a timer, so a temporary
    // written and renamed over its target is flushed once); a change made
    // while a flush runs flushes again when it ends. Nothing waits for it:
    // the main thread only starts the flush, and the program never blocks
    // on it. A failure is reported on the console. The settings a program
    // saves (Plan Paint's settings.txt) survive a reload from here on;
    // before, only the shell's 30-second timer and pagehide flushed, and a
    // reload soon after a save lost it.
    persistSoon() {
      if (GFWeb.persistTimer) return;
      GFWeb.persistTimer = setTimeout(() => {
        GFWeb.persistTimer = 0;
        if (GFWeb.persisting) {
          GFWeb.persistAgain = true;
          return;
        }
        GFWeb.persisting = true;
        FS.syncfs(false, (error) => {
          GFWeb.persisting = false;
          if (error) console.error('GUI.Forms: saving to browser storage failed', error);
          if (GFWeb.persistAgain) {
            GFWeb.persistAgain = false;
            GFWeb.persistSoon();
          }
        });
      }, 0);
    },

    // FS.close's and FS.rename's hooks for saves: the program closing a file
    // it wrote at a save dialog's path, or renaming one onto it, delivers it.
    // Each also flushes a change in a persisted mount (persistSoon), as do
    // removals there.
    hookClose() {
      const close = FS.close;
      FS.close = function (stream) {
        const path = stream.path;
        const written = (stream.flags & 3) !== 0;
        const result = close.call(FS, stream);
        if (written && GFWeb.saves.has(path)) GFWeb.finishSave(path);
        if (written && path && GFWeb.persisted(path)) GFWeb.persistSoon();
        return result;
      };
      // A program that saves atomically writes a temporary file beside the
      // path and renames it over the path (Plan Paint's safe_file.cpp): the
      // rename onto a save dialog's path delivers it, as the close does.
      const rename = FS.rename;
      FS.rename = function (oldPath, newPath) {
        const result = rename.call(FS, oldPath, newPath);
        if (GFWeb.saves.has(newPath)) GFWeb.finishSave(newPath);
        if (GFWeb.persisted(newPath)) GFWeb.persistSoon();
        return result;
      };
      for (const name of ['unlink', 'rmdir']) {
        const remove = FS[name];
        FS[name] = function (path) {
          const kept = GFWeb.persisted(path);
          const result = remove.call(FS, path);
          if (kept) GFWeb.persistSoon();
          return result;
        };
      }
    },

    // The shared clock (emscripten_get_now): every thread of the page reads
    // the same milliseconds.
    now() {
      return performance.timeOrigin + performance.now();
    },

    // The record's frame measurements (web_present.hpp `stats`): a sum,
    // count or maximum the presenting thread keeps for a test to read.
    stat(index, value) {
      HEAPF64[((GFWeb.frame + GFWeb.STATS) >> 3) + index] += value;
    },

    statMax(index, value) {
      const slot = ((GFWeb.frame + GFWeb.STATS) >> 3) + index;
      if (value > HEAPF64[slot]) HEAPF64[slot] = value;
    },

    // The record's words by byte offset.
    word(offset) {
      return Atomics.load(HEAPU32, (GFWeb.frame + offset) >> 2);
    },

    // A field of present `seq`'s entry in the frame-record ring.
    setFrame(seq, field, value) {
      const entry = (seq - 1) % GFWeb.FRAME_ENTRIES;
      HEAPF64[((GFWeb.frame + GFWeb.FRAMES) >> 3) + entry * GFWeb.FRAME_FIELDS + field] = value;
    },

    // The upload of the present now held is done: its ring entry, then the
    // release of the surface (the caller posts the presented record).
    release(started, uploaded) {
      const base = GFWeb.frame;
      const seq = GFWeb.word(GFWeb.PUBLISHED);
      const released = GFWeb.now();
      GFWeb.setFrame(seq, GFWeb.FRAME_UPLOAD_MS, released - started);
      GFWeb.setFrame(seq, GFWeb.FRAME_RELEASED_AT, released);
      GFWeb.setFrame(seq, GFWeb.FRAME_UPLOADED_PIXELS, uploaded);
      if (!GFWeb.undrawnSeq) GFWeb.undrawnSeq = seq;
      HEAPF64[(base + GFWeb.RELEASED_AT) >> 3] = released;
      Atomics.store(HEAPU32, (base + GFWeb.CONSUMED) >> 2, seq);
      Atomics.store(HEAPU32, base >> 2, 0);
      Atomics.notify(HEAP32, base >> 2);
    },

    compile(type, source) {
      const gl = GFWeb.gl;
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      return shader;
    },

    // The WebGL2 context on GFWeb.canvas (the page's canvas element, the
    // OffscreenCanvas the page handed the presenter, or the presenter's own),
    // its quad program and its framebuffers. Called again when a lost
    // context is restored.
    setUpGl() {
      const gl = GFWeb.canvas.getContext('webgl2', {
        alpha: false, premultipliedAlpha: true, antialias: false, depth: false, stencil: false,
        preserveDrawingBuffer: false, desynchronized: false,
      });
      if (!gl) throw new Error('GUI.Forms needs WebGL2');
      GFWeb.gl = gl;
      const vertex = GFWeb.compile(gl.VERTEX_SHADER, `#version 300 es
        in vec2 a_unit;
        uniform vec4 u_rect;
        uniform vec2 u_canvas;
        out vec2 v_uv;
        void main() {
          vec2 device = u_rect.xy + a_unit * u_rect.zw;
          vec2 clip = device / u_canvas * 2.0 - 1.0;
          gl_Position = vec4(clip.x, -clip.y, 0.0, 1.0);
          v_uv = a_unit;
        }`);
      // The raster's bytes are B, G, R, A: uploaded as RGBA they read back
      // swizzled.
      const fragment = GFWeb.compile(gl.FRAGMENT_SHADER, `#version 300 es
        precision mediump float;
        uniform sampler2D u_texture;
        uniform int u_mode;
        uniform int u_opaque;
        uniform vec4 u_color;
        in vec2 v_uv;
        out vec4 colour;
        void main() {
          if (u_mode == 1) { colour = u_color; return; }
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
      GFWeb.program = program;
      GFWeb.uniforms = {
        rect: gl.getUniformLocation(program, 'u_rect'),
        canvas: gl.getUniformLocation(program, 'u_canvas'),
        mode: gl.getUniformLocation(program, 'u_mode'),
        opaque: gl.getUniformLocation(program, 'u_opaque'),
        color: gl.getUniformLocation(program, 'u_color'),
        texture: gl.getUniformLocation(program, 'u_texture'),
      };
      const buffer = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([0, 0, 1, 0, 0, 1, 1, 1]), gl.STATIC_DRAW);
      gl.enableVertexAttribArray(0);
      gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
      gl.useProgram(program);
      gl.uniform1i(GFWeb.uniforms.texture, 0);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      gl.pixelStorei(gl.UNPACK_ALIGNMENT, 4);
      // Uploads read the shared heap directly where the browser takes a view
      // of a SharedArrayBuffer; the first upload checks (upload).
      GFWeb.copyUploads = false;
      GFWeb.uploadChecked = false;
      GFWeb.texture = null;
      GFWeb.textureWidth = 0;
      GFWeb.textureHeight = 0;
      GFWeb.readFramebuffer = gl.createFramebuffer();
      GFWeb.drawFramebuffer = gl.createFramebuffer();
      GFWeb.moveTexture = null;
      GFWeb.moveWidth = 0;
      GFWeb.moveHeight = 0;
      // A test's handle (gfFrameTest): the extension is gone once lost.
      GFWeb.loseContext = gl.getExtension('WEBGL_lose_context');
    },

    // A lost context gives up the surface: the program waits for no present
    // it held (activation 0), and composes everything again when the context
    // is back (activation 1), which uploads the whole surface into the new
    // texture. Installed once per canvas.
    watchContext() {
      GFWeb.canvas.addEventListener('webglcontextlost', (event) => {
        event.preventDefault();
        GFWeb.lost = true;
        GFWeb.texture = null;
        GFWeb.dirty = false;
        GFWeb.stat(GFWeb.STAT_LOSSES, 1);
        // A present not yet uploaded is released unshown: the program
        // composes everything again on the activation.
        if (Atomics.load(HEAPU32, GFWeb.frame >> 2) === 1) GFWeb.release(GFWeb.now(), 0);
        GFWeb.undrawnSeq = 0;
        GFWeb.undrawnSince = 0;
        _gf_web_post_activation(0);
      });
      GFWeb.canvas.addEventListener('webglcontextrestored', () => {
        GFWeb.setUpGl();
        GFWeb.lost = false;
        _gf_web_post_activation(1);
        // A present handed over meanwhile is taken whole into the new texture.
        if (GFWeb.presenting) GFWeb.doorbell();
      });
    },

    // Uploads one rectangle of the surface into `texture`, straight from a
    // view of the module's memory: the browser's copy into GPU memory is the
    // only one. A browser that refuses a view of a SharedArrayBuffer (by an
    // exception, or an error the first upload checks) gets a scratch copy of
    // the rows instead, from then on.
    upload(texture, pixels, rowBytes, left, top, right, bottom) {
      const gl = GFWeb.gl;
      const width = right - left;
      const height = bottom - top;
      if (width <= 0 || height <= 0) return 0;
      gl.bindTexture(gl.TEXTURE_2D, texture);
      const first = pixels + top * rowBytes + left * 4;
      if (!GFWeb.copyUploads) {
        let taken = true;
        try {
          gl.pixelStorei(gl.UNPACK_ROW_LENGTH, rowBytes >> 2);
          gl.texSubImage2D(gl.TEXTURE_2D, 0, left, top, width, height, gl.RGBA, gl.UNSIGNED_BYTE, HEAPU8, first);
          if (!GFWeb.uploadChecked) {
            GFWeb.uploadChecked = true;
            taken = gl.getError() === gl.NO_ERROR;
          }
        } catch (error) {
          taken = false;
        }
        gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
        if (taken) return width * height;
        GFWeb.copyUploads = true;
      }
      const bytes = width * height * 4;
      if (!GFWeb.scratch || GFWeb.scratch.length < bytes) GFWeb.scratch = new Uint8Array(Math.max(bytes, 1 << 20));
      const scratch = GFWeb.scratch;
      const rowLength = width * 4;
      for (let row = 0; row < height; ++row) {
        const from = first + row * rowBytes;
        scratch.set(HEAPU8.subarray(from, from + rowLength), row * rowLength);
      }
      gl.texSubImage2D(gl.TEXTURE_2D, 0, left, top, width, height, gl.RGBA, gl.UNSIGNED_BYTE, scratch, 0);
      return width * height;
    },

    // Moves the texture's pixels at left, top, right, bottom by dx, dy, as
    // the program moved them in the surface. WebGL2 forbids a blit within
    // one texture, so the source goes to the scratch texture and back.
    applyMove(left, top, right, bottom, dx, dy) {
      const gl = GFWeb.gl;
      const width = right - left;
      const height = bottom - top;
      if (width <= 0 || height <= 0) return;
      if (!GFWeb.moveTexture || GFWeb.moveWidth < width || GFWeb.moveHeight < height) {
        if (GFWeb.moveTexture) gl.deleteTexture(GFWeb.moveTexture);
        const scratchWidth = Math.max(width, GFWeb.moveWidth);
        const scratchHeight = Math.max(height, GFWeb.moveHeight);
        const texture = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, texture);
        gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, scratchWidth, scratchHeight);
        GFWeb.moveTexture = texture;
        GFWeb.moveWidth = scratchWidth;
        GFWeb.moveHeight = scratchHeight;
      }
      const read = GFWeb.readFramebuffer;
      const draw = GFWeb.drawFramebuffer;
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, read);
      gl.framebufferTexture2D(gl.READ_FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, GFWeb.texture, 0);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, draw);
      gl.framebufferTexture2D(gl.DRAW_FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, GFWeb.moveTexture, 0);
      gl.blitFramebuffer(left, top, right, bottom, 0, 0, width, height, gl.COLOR_BUFFER_BIT, gl.NEAREST);
      gl.framebufferTexture2D(gl.READ_FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, GFWeb.moveTexture, 0);
      gl.framebufferTexture2D(gl.DRAW_FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, GFWeb.texture, 0);
      gl.blitFramebuffer(0, 0, width, height, left + dx, top + dy, right + dx, bottom + dy, gl.COLOR_BUFFER_BIT,
                         gl.NEAREST);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, null);
    },

    // Takes the handed-over present into the texture: the moves first, in
    // order, on what the texture shows, then only the exposed bands and the
    // damage (a new size uploads the whole surface). Returns the pixels
    // uploaded. The caller holds `pending` at 1, so the program writes none
    // of these pixels meanwhile.
    takeRecord() {
      const gl = GFWeb.gl;
      const base = GFWeb.frame;
      const word = base >> 2;
      const width = HEAPU32[word + 1];
      const height = HEAPU32[word + 2];
      const pixels = HEAPU32[word + 3];
      const rowBytes = HEAPU32[word + 4];
      const rectCount = HEAPU32[word + 5];
      const moveCount = HEAPU32[word + (GFWeb.MOVE_COUNT >> 2)];
      if (GFWeb.canvas.width !== width) GFWeb.canvas.width = width;
      if (GFWeb.canvas.height !== height) GFWeb.canvas.height = height;
      if (!GFWeb.texture || GFWeb.textureWidth !== width || GFWeb.textureHeight !== height) {
        if (GFWeb.texture) gl.deleteTexture(GFWeb.texture);
        const texture = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, texture);
        gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, width, height);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        GFWeb.texture = texture;
        GFWeb.textureWidth = width;
        GFWeb.textureHeight = height;
        return GFWeb.upload(GFWeb.texture, pixels, rowBytes, 0, 0, width, height);
      }
      for (let move = 0; move < moveCount; ++move) {
        const m = (base + GFWeb.MOVES) / 4 + move * 6;
        GFWeb.applyMove(HEAP32[m], HEAP32[m + 1], HEAP32[m + 2], HEAP32[m + 3], HEAP32[m + 4], HEAP32[m + 5]);
      }
      GFWeb.stat(GFWeb.STAT_MOVES, moveCount);
      let uploaded = 0;
      for (let rect = 0; rect < rectCount; ++rect) {
        const r = (base + GFWeb.RECTS) / 4 + rect * 4;
        uploaded += GFWeb.upload(GFWeb.texture, pixels, rowBytes, HEAP32[r], HEAP32[r + 1], HEAP32[r + 2],
                                 HEAP32[r + 3]);
      }
      return uploaded;
    },

    // Draws the texture over the canvas: one quad. What the texture holds is
    // whole (the moves and uploads keep it so), so the newest upload wins.
    draw() {
      const started = GFWeb.now();
      const gl = GFWeb.gl;
      const width = GFWeb.textureWidth;
      const height = GFWeb.textureHeight;
      gl.viewport(0, 0, width, height);
      gl.useProgram(GFWeb.program);
      gl.uniform2f(GFWeb.uniforms.canvas, width, height);
      gl.uniform4f(GFWeb.uniforms.rect, 0, 0, width, height);
      gl.uniform1i(GFWeb.uniforms.mode, 0);
      gl.uniform1i(GFWeb.uniforms.opaque, 1);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, GFWeb.texture);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
      const drawn = GFWeb.now();
      GFWeb.stat(GFWeb.STAT_DRAWS, 1);
      GFWeb.stat(GFWeb.STAT_DRAW_MS, drawn - started);
      GFWeb.statMax(GFWeb.STAT_DRAW_MAX, drawn - started);
      if (GFWeb.undrawnSince) {
        // From the oldest present this draw shows being handed over.
        GFWeb.stat(GFWeb.STAT_LATENCY_MS, drawn - GFWeb.undrawnSince);
        GFWeb.statMax(GFWeb.STAT_LATENCY_MAX, drawn - GFWeb.undrawnSince);
        GFWeb.undrawnSince = 0;
      }
      if (GFWeb.undrawnSeq) {
        const last = GFWeb.word(GFWeb.CONSUMED);
        for (let seq = GFWeb.undrawnSeq; seq <= last; ++seq) GFWeb.setFrame(seq, GFWeb.FRAME_DRAWN_AT, drawn);
        GFWeb.undrawnSeq = 0;
      }
      GFWeb.dirty = false;
      return drawn;
    },

    // The page's main thread presents (WebPresentVariant::legacy): on its
    // animation frame it takes the record, draws, releases the surface and
    // posts the presented record with when it drew.
    present() {
      GFWeb.presentScheduled = false;
      const base = GFWeb.frame;
      if (Atomics.load(HEAPU32, base >> 2) !== 1 || !GFWeb.gl || GFWeb.lost) return;
      const started = GFWeb.now();
      const uploaded = GFWeb.takeRecord();
      const published = HEAPF64[(base + GFWeb.PUBLISHED_AT) >> 3];
      GFWeb.undrawnSince = published;
      GFWeb.notePresent(started, uploaded);
      const seq = GFWeb.word(GFWeb.PUBLISHED);
      GFWeb.setFrame(seq, GFWeb.FRAME_UPLOAD_MS, GFWeb.now() - started);
      GFWeb.setFrame(seq, GFWeb.FRAME_UPLOADED_PIXELS, uploaded);
      Atomics.store(HEAPU32, (base + GFWeb.CONSUMED) >> 2, seq);
      GFWeb.undrawnSeq = seq;
      const drawn = GFWeb.draw();
      GFWeb.setFrame(seq, GFWeb.FRAME_RELEASED_AT, GFWeb.now());
      HEAPF64[(base + GFWeb.RELEASED_AT) >> 3] = GFWeb.now();
      GFWeb.stat(GFWeb.STAT_RELEASE_MS, GFWeb.now() - published);
      GFWeb.statMax(GFWeb.STAT_RELEASE_MAX, GFWeb.now() - published);
      Atomics.store(HEAPU32, base >> 2, 0);
      // The program stamps the record on its own clock, less this age.
      _gf_web_post_presented(GFWeb.now() - drawn);
    },

    notePresent(started, uploaded) {
      const taken = GFWeb.now() - started;
      GFWeb.stat(GFWeb.STAT_UPLOADS, 1);
      GFWeb.stat(GFWeb.STAT_UPLOAD_MS, taken);
      GFWeb.statMax(GFWeb.STAT_UPLOAD_MAX, taken);
      GFWeb.stat(GFWeb.STAT_UPLOAD_PIXELS, uploaded);
    },

    // The display word: the pacing thread's animation frame counts it,
    // stamps it and notifies it.
    displayFrame(time) {
      const base = GFWeb.frame;
      Atomics.add(HEAPU32, (base + GFWeb.DISPLAY_COUNT) >> 2, 1);
      HEAPF64[(base + GFWeb.DISPLAY_TIME) >> 3] = performance.timeOrigin + time;
      Atomics.notify(HEAP32, (base + GFWeb.DISPLAY_COUNT) >> 2);
      GFWeb.stat(GFWeb.STAT_TICKS, 1);
    },

    // A frame record while the program wants frames and holds no present:
    // one held is answered by its presented record, which wakes it already.
    postFrame(time) {
      if (GFWeb.word(GFWeb.FRAMES_WANTED) === 0 && !GFWeb.framesWanted) return false;
      if (Atomics.load(HEAPU32, GFWeb.frame >> 2) === 1) return true;
      _gf_web_post_frame(time);
      GFWeb.stat(GFWeb.STAT_FRAME_RECORDS, 1);
      return true;
    },

    // The page's animation frame, where the page paces: the main thread
    // presents (legacy), rings the presenter to draw (page-paced), or shows
    // the newest bitmap (bitmap).
    tick(time) {
      GFWeb.presentScheduled = false;
      const started = GFWeb.now();
      const variant = GFWeb.variant;
      if (variant === GFWeb.LEGACY) {
        GFWeb.present();
      } else if (variant === GFWeb.BITMAP) {
        GFWeb.showBitmap();
      }
      if (variant !== GFWeb.LEGACY) GFWeb.displayFrame(time);
      if (variant === GFWeb.PAGE_PACED) _gf_web_ring_presenter();
      const wanted = GFWeb.postFrame(time);
      GFWeb.stat(GFWeb.STAT_TICK_MS, GFWeb.now() - started);
      if (wanted) GFWeb.schedule();
    },

    schedule() {
      if (GFWeb.presentScheduled) return;
      if (document.hidden) {
        // A hidden page gets no display frames. Only the main thread's own
        // present goes on from a timer: the program waits for it.
        if (GFWeb.variant !== GFWeb.LEGACY) return;
        GFWeb.presentScheduled = true;
        setTimeout(() => GFWeb.tick(performance.now()), 0);
        return;
      }
      GFWeb.presentScheduled = true;
      requestAnimationFrame(GFWeb.tick);
    },

    // The newest bitmap the presenter posted, shown in the bitmaprenderer
    // canvas (WebPresentVariant::bitmap).
    showBitmap() {
      const bitmap = GFWeb.nextBitmap;
      if (!bitmap) return;
      GFWeb.nextBitmap = null;
      const started = GFWeb.now();
      if (GFWeb.canvas.width !== bitmap.width) GFWeb.canvas.width = bitmap.width;
      if (GFWeb.canvas.height !== bitmap.height) GFWeb.canvas.height = bitmap.height;
      GFWeb.bitmapContext.transferFromImageBitmap(bitmap);
      GFWeb.stat(GFWeb.STAT_SHOWS, 1);
      GFWeb.stat(GFWeb.STAT_SHOW_MS, GFWeb.now() - started);
    },

    // The presenter's messages to the page (a field gfHost and no cmd, which
    // Emscripten's own handlers pass over).
    pageMessage(event) {
      const data = event.data;
      if (!data || !data.gfHost) return;
      if (data.gfHost === 'frames') {
        GFWeb.framesWanted = data.wanted !== 0;
        if (GFWeb.framesWanted) GFWeb.schedule();
      } else if (data.gfHost === 'tick') {
        GFWeb.schedule();
      } else if (data.gfHost === 'bitmap') {
        if (GFWeb.nextBitmap) {
          // The newest wins, as a mailbox swap chain would have it.
          GFWeb.nextBitmap.close();
          GFWeb.stat(GFWeb.STAT_DROPPED, 1);
        }
        GFWeb.nextBitmap = data.bitmap;
        GFWeb.schedule();
      }
    },

    // Who presents, by the page's features, once at the start: the
    // presenter wherever a canvas can be handed to a worker and WebGL2 runs
    // on an OffscreenCanvas; its bitmaps where only the second holds; the
    // main thread otherwise. A test may force one (the gf-present query or
    // Module.guiFormsPresent: presenter, page-paced, bitmap, legacy) and
    // the presenter's wake (gf-wake: notify, proxied).
    pageVariant(canvas) {
      const offscreen = typeof OffscreenCanvas === 'function';
      const transfer = offscreen && typeof canvas.transferControlToOffscreen === 'function';
      let webgl = false;
      if (offscreen) {
        try {
          const probe = new OffscreenCanvas(1, 1).getContext('webgl2');
          webgl = !!probe;
          const lose = probe && probe.getExtension('WEBGL_lose_context');
          if (lose) lose.loseContext();
        } catch (error) {
        }
      }
      let variant = transfer && webgl ? GFWeb.PRESENTER : (webgl ? GFWeb.BITMAP : GFWeb.LEGACY);
      const query = new URLSearchParams(location.search);
      const forced = Module['guiFormsPresent'] || query.get('gf-present');
      const named = { 'presenter': GFWeb.PRESENTER, 'page-paced': GFWeb.PAGE_PACED, 'bitmap': GFWeb.BITMAP,
                      'legacy': GFWeb.LEGACY }[forced];
      if (named === GFWeb.LEGACY || (named === GFWeb.BITMAP && webgl) || (named && transfer && webgl)) variant = named;
      const wake = { 'notify': 1, 'proxied': 2 }[Module['guiFormsPresenterWake'] || query.get('gf-wake')];
      // The presenter reads 256 + a mode as a forced wake.
      if (wake) Atomics.store(HEAPU32, (GFWeb.frame + GFWeb.WAKE) >> 2, 256 + wake);
      return variant;
    },

    // A test's view of the frame measurements (gfFrameStats) and its
    // context loss (gfFrameTest('lose', ms)).
    installTestHooks() {
      const names = ['uploads', 'uploadMs', 'uploadMaxMs', 'releaseMs', 'releaseMaxMs', 'draws', 'drawMs',
                     'drawMaxMs', 'latencyMs', 'latencyMaxMs', 'ticks', 'frameRecords', 'uploadPixels', 'shows',
                     'showMs', 'droppedBitmaps', 'contextLosses', 'tickMs', 'moves', 'commitMs',
                     'damagePixels', 'movedPixels', 'scrollsRefused', 'scrollRefusedPixels', 'unusedSlot', 'turnMs',
                     'scrolls', 'programPresents'];
      const fields = ['seq', 'acquiredAt', 'presentedAt', 'previousReleaseAt', 'inputAt', 'rects', 'damagePixels',
                      'damageLeft', 'damageTop', 'damageRight', 'damageBottom', 'moves', 'movedPixels', 'scrolls',
                      'scrollPixels', 'scrollsRefused', 'scrollRefusedPixels', 'surfacePixels', 'uploadMs',
                      'releasedAt', 'drawnAt', 'uploadedPixels', 'moveLeft', 'moveTop', 'moveRight', 'moveBottom',
                      'moveDx', 'moveDy'];
      // The frame-record ring, oldest first, with what follows from it: the
      // first damaged rectangles, the program's turn (from the later of the
      // release before it and the first input since, to the present),
      // the release wait and the time to the draw, all in milliseconds.
      window.gfFrameRing = () => {
        const first = (GFWeb.frame + GFWeb.FRAMES) >> 3;
        const entries = [];
        for (let entry = 0; entry < GFWeb.FRAME_ENTRIES; ++entry) {
          const at = first + entry * GFWeb.FRAME_FIELDS;
          if (!HEAPF64[at]) continue;
          const frame = {};
          for (let index = 0; index < fields.length; ++index) frame[fields[index]] = HEAPF64[at + index];
          frame.rectList = [];
          for (let rect = 0; rect < Math.min(3, frame.rects); ++rect) {
            const r = at + 28 + rect * 4;
            frame.rectList.push([HEAPF64[r], HEAPF64[r + 1], HEAPF64[r + 2], HEAPF64[r + 3]]);
          }
          frame.turnMs = frame.presentedAt - Math.max(frame.previousReleaseAt, frame.inputAt);
          frame.releaseWaitMs = frame.releasedAt ? frame.releasedAt - frame.presentedAt : null;
          frame.toDrawMs = frame.drawnAt ? frame.drawnAt - frame.presentedAt : null;
          entries.push(frame);
        }
        entries.sort((a, b) => a.seq - b.seq);
        return entries;
      };
      window.gfFrameStats = () => {
        const stats = { variant: ['none', 'presenter', 'page-paced', 'bitmap', 'legacy'][GFWeb.word(GFWeb.VARIANT)],
                        wake: ['none', 'notify', 'proxied'][GFWeb.word(GFWeb.WAKE)] || 'none',
                        presents: GFWeb.word(GFWeb.PUBLISHED), displayFrames: GFWeb.word(GFWeb.DISPLAY_COUNT),
                        copyUploads: GFWeb.copyUploads, at: GFWeb.now() };
        const first = (GFWeb.frame + GFWeb.STATS) >> 3;
        for (let index = 0; index < names.length; ++index) stats[names[index]] = HEAPF64[first + index];
        return stats;
      };
      // A memory census: the linear memory (which never shrinks, so its size
      // is the high-water mark), the break, the static data, the heap's
      // figures (STXlib's allocator's where malloc is STXlib's, v[9] = 1;
      // dlmalloc's otherwise), the fixed region where the build has one
      // (v[10..15]: budget, span, committed, peak committed, in use, peak in
      // use; v[10] = 0 otherwise), the window manager's cache bytes and the
      // fixed region's latest refused request (v[16..19]), the threads, and, with `scan`, the 64 KiB
      // pages above the static data that hold any nonzero byte (an upper
      // bound of what is live: STXlib zeroes what it reserves and
      // decommits), per 64 MiB. The census's length is the program's
      // (gf_web_memory_census_length; web_surface_host.hpp).
      window.gfMemory = (scan) => {
        const length = _gf_web_memory_census_length();
        const out = _malloc(length * 8);
        _gf_web_memory_census(out);
        const v = Array.from(HEAPF64.subarray(out >> 3, (out >> 3) + length));
        _free(out);
        const mib = (x) => +(x / 1048576).toFixed(1);
        const heap = v[9] === 1
          ? { heapOwner: 'stxlib', heldMiB: mib(v[3]), freeListMiB: mib(v[4]), reservedMiB: mib(v[5]),
              freeRanges: v[6] }
          : { heapOwner: 'dlmalloc', mallocArenaMiB: mib(v[3]), mallocMappedMiB: mib(v[4]),
              mallocInUseMiB: mib(v[5]), mallocFreeMiB: mib(v[6]) };
        const census = Object.assign({ heapMiB: mib(v[0]), breakMiB: mib(v[1]), staticMiB: mib(v[2]) }, heap, {
                         surfaceMiB: mib(v[7]), threadStackKiB: v[8] / 1024,
                         threads: Object.keys(PThread.pthreads).length, idleWorkers: PThread.unusedWorkers.length,
                         hardwareConcurrency: navigator.hardwareConcurrency || 0 });
        if (v[10] > 0) {
          census.fixedRegion = { budgetMiB: mib(v[10]), spanMiB: mib(v[11]), committedMiB: mib(v[12]),
                                 peakMiB: mib(v[13]), inUseMiB: mib(v[14]), peakInUseMiB: mib(v[15]) };
          if (length >= 20) census.fixedRegion.refusedLastMiB = mib(v[19]);
        }
        // The window manager's caches (v[16..18]; the static build only).
        if (length >= 20) {
          census.caches = { partRastersMiB: mib(v[16]), finishTilesMiB: mib(v[17]), sharedBakesMiB: mib(v[18]) };
        }
        // Each thread's stack: its size, and how deep it has been written
        // (the lowest nonzero word above its low end: an upper bound, since
        // a stack reused from freed memory may start dirty).
        census.stacks = [];
        for (const thread of [_pthread_self()].concat(Object.keys(PThread.pthreads).map(Number))) {
          const high = HEAPU32[(thread + {{{ C_STRUCTS.pthread.stack }}}) >> 2];
          const size = HEAPU32[(thread + {{{ C_STRUCTS.pthread.stack_size }}}) >> 2];
          if (!high || !size) continue;
          let at = (high - size) >> 2;
          while (at < (high >> 2) && HEAPU32[at] === 0) ++at;
          census.stacks.push({ sizeKiB: size / 1024, deepestKiB: +((high - (at << 2)) / 1024).toFixed(1) });
        }
        if (scan) {
          const words = new Uint32Array(HEAPU8.buffer, 0, HEAPU8.length >> 2);
          const page = 16384;
          const perRegion = [];
          let nonzero = 0;
          for (let at = Math.floor(v[2] / 65536) * page; at < words.length; at += page) {
            let used = false;
            for (let word = at; word < at + page; ++word) if (words[word] !== 0) { used = true; break; }
            if (!used) continue;
            nonzero += 1;
            const region = Math.floor(at / (page * 1024));
            perRegion[region] = (perRegion[region] || 0) + 1;
          }
          census.nonzeroMiB = +(nonzero / 16).toFixed(1);
          census.nonzeroMiBPer64MiB = Array.from(perRegion, (pages) => +((pages || 0) / 16).toFixed(1));
        }
        return census;
      };
      window.gfFrameTest = (what, milliseconds) => {
        if (what !== 'lose') return;
        if (GFWeb.presenterWorker) {
          GFWeb.presenterWorker.postMessage({ gfHost: 'lose', ms: milliseconds || 500 });
          return;
        }
        const lose = GFWeb.loseContext;
        if (!lose) return;
        lose.loseContext();
        setTimeout(() => lose.restoreContext(), milliseconds || 500);
      };
    },

    // The presenter's half, on its own thread. It never blocks: each step is
    // a callback of its worker's event loop (a ring, an animation frame, a
    // message from the page).
    presenterStart(frame) {
      GFWeb.frame = frame;
      GFWeb.presenting = true;
      let variant = GFWeb.word(GFWeb.VARIANT);
      // Without animation frames in a worker, the page's paces it.
      if (variant === GFWeb.PRESENTER && typeof self.requestAnimationFrame !== 'function') variant = GFWeb.PAGE_PACED;
      GFWeb.variant = variant;
      Atomics.store(HEAPU32, (frame + GFWeb.VARIANT) >> 2, variant);
      if (variant === GFWeb.BITMAP) {
        GFWeb.canvas = new OffscreenCanvas(1, 1);
        GFWeb.setUpGl();
        GFWeb.watchContext();
      }
      self.addEventListener('message', GFWeb.presenterMessage);
      const asked = GFWeb.word(GFWeb.WAKE);
      // A test may force the proxied wake (256 + 2); notify needs waitAsync.
      const wake = asked === 258 || typeof Atomics.waitAsync !== 'function' ? 2 : 1;
      Atomics.store(HEAPU32, (frame + GFWeb.WAKE) >> 2, wake);
      if (wake === 1) {
        GFWeb.awaitDoorbell();
      } else {
        GFWeb.doorbell();
      }
    },

    // Waits on the doorbell without blocking: read it, answer what the
    // record holds, then wait for it to move past what was read (a ring in
    // between makes the wait return at once, and the loop goes round).
    awaitDoorbell() {
      const index = (GFWeb.frame + GFWeb.DOORBELL) >> 2;
      for (;;) {
        const seen = Atomics.load(HEAP32, index);
        GFWeb.doorbell();
        const waited = Atomics.waitAsync(HEAP32, index, seen);
        if (waited.async) {
          waited.value.then(GFWeb.awaitDoorbell);
          return;
        }
      }
    },

    // A ring: upload a handed-over present at once and release the surface,
    // then draw where this thread paces, or ask for a frame.
    doorbell() {
      const base = GFWeb.frame;
      if (GFWeb.lost && Atomics.load(HEAPU32, base >> 2) === 1) {
        // Handed over while the context is lost: released unshown, as the
        // loss released the one before; the restore composes everything.
        GFWeb.release(GFWeb.now(), 0);
        _gf_web_post_released();
      }
      if (GFWeb.gl && !GFWeb.lost && Atomics.load(HEAPU32, base >> 2) === 1) {
        const started = GFWeb.now();
        const uploaded = GFWeb.takeRecord();
        const published = HEAPF64[(base + GFWeb.PUBLISHED_AT) >> 3];
        GFWeb.notePresent(started, uploaded);
        if (!GFWeb.undrawnSince) GFWeb.undrawnSince = published;
        GFWeb.dirty = true;
        GFWeb.release(started, uploaded);
        const released = GFWeb.now() - published;
        GFWeb.stat(GFWeb.STAT_RELEASE_MS, released);
        GFWeb.statMax(GFWeb.STAT_RELEASE_MAX, released);
        _gf_web_post_released();
      }
      const wanted = GFWeb.word(GFWeb.FRAMES_WANTED) !== 0;
      const variant = GFWeb.variant;
      if (variant === GFWeb.PRESENTER) {
        if (GFWeb.dirty || wanted || GFWeb.tickWanted) GFWeb.requestFrame();
        return;
      }
      // The page paces: it hears of the program's frames from here.
      if (wanted !== GFWeb.framesWanted) {
        GFWeb.framesWanted = wanted;
        postMessage({ gfHost: 'frames', wanted: wanted ? 1 : 0 });
      }
      if (variant === GFWeb.BITMAP) {
        if (GFWeb.dirty) GFWeb.postBitmap();
        return;
      }
      const display = GFWeb.word(GFWeb.DISPLAY_COUNT);
      if (display !== GFWeb.lastDisplay) {
        GFWeb.lastDisplay = display;
        GFWeb.tickAsked = false;
        // Shown when this callback returns (the worker's implicit commit).
        if (GFWeb.dirty && GFWeb.gl && !GFWeb.lost) GFWeb.draw();
      }
      if (GFWeb.dirty && !GFWeb.tickAsked) {
        GFWeb.tickAsked = true;
        postMessage({ gfHost: 'tick' });
      }
    },

    requestFrame() {
      if (GFWeb.frameRequested) return;
      GFWeb.frameRequested = true;
      requestAnimationFrame(GFWeb.presenterFrame);
    },

    // The presenter's animation frame (WebPresentVariant::presenter): draw
    // what was uploaded since the last one, which shows when this callback
    // returns; count the display word; post a frame record while the
    // program wants frames. It stops after one idle frame.
    presenterFrame(time) {
      GFWeb.frameRequested = false;
      GFWeb.tickWanted = false;
      const started = GFWeb.now();
      let drew = false;
      if (GFWeb.dirty && GFWeb.gl && !GFWeb.lost) {
        GFWeb.draw();
        drew = true;
      }
      GFWeb.displayFrame(time);
      const wanted = GFWeb.postFrame(time);
      GFWeb.stat(GFWeb.STAT_TICK_MS, GFWeb.now() - started);
      if (wanted || drew) GFWeb.requestFrame();
    },

    // WebPresentVariant::bitmap: draw now, and hand the frame to the page.
    postBitmap() {
      // A context lost before its event has fired refuses the transfer; the
      // frame waits for the restore, which composes everything again.
      if (!GFWeb.gl || GFWeb.lost || GFWeb.gl.isContextLost()) return;
      const drawn = GFWeb.draw();
      let bitmap;
      try {
        bitmap = GFWeb.canvas.transferToImageBitmap();
      } catch (error) {
        return;
      }
      postMessage({ gfHost: 'bitmap', bitmap: bitmap }, [bitmap]);
      GFWeb.stat(GFWeb.STAT_COMMIT_MS, GFWeb.now() - drawn);
    },

    // The page's messages to the presenter.
    presenterMessage(event) {
      const data = event.data;
      if (!data || !data.gfHost) return;
      if (data.gfHost === 'canvas') {
        GFWeb.canvas = data.canvas;
        GFWeb.setUpGl();
        GFWeb.watchContext();
        GFWeb.doorbell();
      } else if (data.gfHost === 'tick') {
        // The page became visible: one frame, so the first is current.
        GFWeb.tickWanted = true;
        if (GFWeb.variant === GFWeb.PRESENTER) GFWeb.requestFrame();
      } else if (data.gfHost === 'lose') {
        const lose = GFWeb.loseContext;
        if (!lose) return;
        lose.loseContext();
        setTimeout(() => lose.restoreContext(), data.ms);
      }
    },

    postResize() {
      const box = GFWeb.canvas.getBoundingClientRect();
      _gf_web_post_resize(Math.max(1, box.width), Math.max(1, box.height), window.devicePixelRatio || 1);
      GFWeb.postSafeInsets();
    },

    // The visible-area guarantee (stage VA): the part of the canvas the
    // browser does not show, as safe insets. The visual viewport is the
    // part of the page on screen (after pinch zoom, an on-screen keyboard
    // or a toolbar over the page); a canvas placed partly outside it, or
    // partly scrolled away, has those edges hidden. Both boxes are in CSS
    // pixels of the layout viewport.
    postSafeInsets() {
      const box = GFWeb.canvas.getBoundingClientRect();
      const view = window.visualViewport;
      const viewLeft = view ? view.offsetLeft : 0;
      const viewTop = view ? view.offsetTop : 0;
      const viewWidth = view ? view.width : window.innerWidth;
      const viewHeight = view ? view.height : window.innerHeight;
      const clamp = (value, limit) => Math.min(Math.max(0, value), limit);
      const left = clamp(viewLeft - box.left, box.width);
      const top = clamp(viewTop - box.top, box.height);
      const right = clamp(box.right - (viewLeft + viewWidth), box.width);
      const bottom = clamp(box.bottom - (viewTop + viewHeight), box.height);
      const key = left + ',' + top + ',' + right + ',' + bottom;
      if (key === GFWeb.lastSafeInsets) return;
      GFWeb.lastSafeInsets = key;
      _gf_web_post_safe_insets(left, top, right, bottom);
    },

    watchScale() {
      if (GFWeb.ended) return;
      const query = window.matchMedia('(resolution: ' + (window.devicePixelRatio || 1) + 'dppx)');
      query.addEventListener('change', () => { GFWeb.postResize(); GFWeb.watchScale(); },
                             GFWeb.listenerOptions({ once: true }));
    },

    // The options of every listener that posts to the program: the
    // listening signal, so that silence removes them all.
    listenerOptions(options) {
      return Object.assign({}, options || {}, { signal: GFWeb.listening.signal });
    },

    // Ends what reaches the program: no listener of its records or resize
    // watch runs again, and a key waiting for its paste is dropped. The
    // canvas keeps its last frame, and persistence (persistSoon) goes on.
    silence() {
      GFWeb.ended = true;
      if (GFWeb.listening) GFWeb.listening.abort();
      if (GFWeb.observer) GFWeb.observer.disconnect();
      if (GFWeb.pendingPaste) clearTimeout(GFWeb.pendingPaste.timer);
      GFWeb.pendingPaste = null;
    },

    pointer(action, event) {
      GFWeb.lastPointer = event.pointerId;
      const position = GFWeb.position(event);
      _gf_web_post_pointer(action, position[0], position[1], event.button, event.pointerId,
                           GFWeb.modifiers(event), event.timeStamp);
    },

    // Keys the browser keeps: printable text goes on to the input element
    // (its input event carries the text), and copy, cut and paste reach
    // their clipboard events. Every other key is the program's.
    browserKeeps(event) {
      const command = event.ctrlKey || event.metaKey;
      if (command && !event.altKey && (event.code === 'KeyC' || event.code === 'KeyX' || event.code === 'KeyV'))
        return true;
      return !command && !event.altKey && event.key.length === 1;
    },

    postKey(down, event) {
      const code = stringToNewUTF8(event.code || '');
      try {
        _gf_web_post_key(down ? 1 : 0, event.repeat ? 1 : 0, code, GFWeb.modifiers(event));
      } finally {
        _free(code);
      }
    },

    flushPaste() {
      const pending = GFWeb.pendingPaste;
      if (!pending) return;
      GFWeb.pendingPaste = null;
      clearTimeout(pending.timer);
      GFWeb.postKey(true, pending.event);
    },

    listen() {
      const canvas = GFWeb.canvas;
      GFWeb.listening = new AbortController();
      // A program that stopped (an abort, a fail-fast) takes no more
      // records: its listeners end with it. The page's own work (a flush of
      // the persisted files) goes on.
      const aborted = Module['onAbort'];
      Module['onAbort'] = (what) => {
        GFWeb.silence();
        if (typeof aborted === 'function') aborted(what);
      };
      const input = document.createElement('textarea');
      input.className = 'gui-forms-input';
      input.setAttribute('autocomplete', 'off');
      input.setAttribute('autocapitalize', 'off');
      input.setAttribute('spellcheck', 'false');
      // The keyboard's target, and focused whenever the page is: so it is in
      // the accessibility tree (a focused element must not be aria-hidden),
      // as the one text box the page offers, named by the program's title.
      // The host publishes no other accessibility (web_capabilities); while
      // no text control has the keyboard it is read-only (place_input).
      input.setAttribute('aria-label', document.title || 'GUI.Forms');
      input.setAttribute('aria-readonly', 'true');
      input.style.cssText = 'position:absolute;left:0;top:0;width:1px;height:1px;opacity:0;padding:0;border:0;' +
                            'resize:none;overflow:hidden;white-space:pre;z-index:-1;';
      (canvas.parentElement || document.body).append(input);
      GFWeb.input = input;
      canvas.tabIndex = -1;
      canvas.style.touchAction = 'none';
      canvas.addEventListener('pointerdown', (event) => {
        input.focus({ preventScroll: true });
        canvas.setPointerCapture(event.pointerId);
        GFWeb.pointer(1, event);
        event.preventDefault();
      }, GFWeb.listenerOptions());
      canvas.addEventListener('pointermove', (event) => GFWeb.pointer(0, event), GFWeb.listenerOptions());
      canvas.addEventListener('pointerup', (event) => GFWeb.pointer(2, event), GFWeb.listenerOptions());
      canvas.addEventListener('pointercancel', (event) => GFWeb.pointer(5, event), GFWeb.listenerOptions());
      canvas.addEventListener('pointerenter', (event) => GFWeb.pointer(3, event), GFWeb.listenerOptions());
      canvas.addEventListener('pointerleave', (event) => GFWeb.pointer(4, event), GFWeb.listenerOptions());
      canvas.addEventListener('contextmenu', (event) => event.preventDefault(), GFWeb.listenerOptions());
      canvas.addEventListener('wheel', (event) => {
        const position = GFWeb.position(event);
        _gf_web_post_wheel(position[0], position[1], event.deltaX, event.deltaY, event.deltaMode,
                           GFWeb.modifiers(event));
        event.preventDefault();
      }, GFWeb.listenerOptions({ passive: false }));
      input.addEventListener('keydown', (event) => {
        if (event.isComposing || event.keyCode === 229) return;
        GFWeb.skipInput = false;
        const command = event.ctrlKey || event.metaKey;
        if (command && event.code === 'KeyV' && !event.altKey) {
          // The key waits for the paste event, so the program reads the
          // pasted text when it handles the key.
          GFWeb.flushPaste();
          GFWeb.pendingPaste = { event: event, timer: setTimeout(GFWeb.flushPaste, 50) };
          return;
        }
        GFWeb.postKey(true, event);
        if (!GFWeb.browserKeeps(event)) event.preventDefault();
      }, GFWeb.listenerOptions());
      input.addEventListener('keyup', (event) => {
        if (event.isComposing || event.keyCode === 229) return;
        GFWeb.flushPaste();
        GFWeb.postKey(false, event);
        if (!GFWeb.browserKeeps(event)) event.preventDefault();
      }, GFWeb.listenerOptions());
      input.addEventListener('input', (event) => {
        if (event.isComposing || GFWeb.composing) return;
        const text = input.value;
        input.value = '';
        if (GFWeb.skipInput) {
          GFWeb.skipInput = false;
          return;
        }
        if (text !== '') GFWeb.postString((pointer) => _gf_web_post_text(pointer, 0), text);
      }, GFWeb.listenerOptions());
      input.addEventListener('compositionstart', () => { GFWeb.composing = true; }, GFWeb.listenerOptions());
      input.addEventListener('compositionupdate', (event) => {
        GFWeb.postString((pointer) => _gf_web_post_text(pointer, 1), event.data || '');
      }, GFWeb.listenerOptions());
      input.addEventListener('compositionend', (event) => {
        GFWeb.composing = false;
        GFWeb.skipInput = true;
        input.value = '';
        const text = event.data || '';
        if (text === '') {
          GFWeb.postString((pointer) => _gf_web_post_text(pointer, 1), '');
        } else {
          GFWeb.postString((pointer) => _gf_web_post_text(pointer, 0), text);
        }
      }, GFWeb.listenerOptions());
      // The program writes the clipboard itself (navigator.clipboard), once
      // it has handled the key.
      input.addEventListener('copy', (event) => event.preventDefault(), GFWeb.listenerOptions());
      input.addEventListener('cut', (event) => event.preventDefault(), GFWeb.listenerOptions());
      input.addEventListener('paste', (event) => {
        const text = event.clipboardData ? event.clipboardData.getData('text/plain') : '';
        GFWeb.clipboard = text;
        GFWeb.postString(_gf_web_post_clipboard, text);
        GFWeb.flushPaste();
        event.preventDefault();
      }, GFWeb.listenerOptions());
      input.addEventListener('focus', () => _gf_web_post_focus(1), GFWeb.listenerOptions());
      input.addEventListener('blur', () => _gf_web_post_focus(0), GFWeb.listenerOptions());
      // A high-integrity build exports no drop entry (web_page_exports.cpp),
      // so the page takes no drops.
      if (typeof _gf_web_post_drop === 'function') {
      canvas.addEventListener('dragover', (event) => {
        event.preventDefault();
        if (event.dataTransfer) event.dataTransfer.dropEffect = 'copy';
      }, GFWeb.listenerOptions());
      canvas.addEventListener('drop', async (event) => {
        event.preventDefault();
        if (!event.dataTransfer || event.dataTransfer.files.length === 0) return;
        const position = GFWeb.position(event);
        const modifiers = GFWeb.modifiers(event);
        GFWeb.drops = (GFWeb.drops || 0) + 1;
        let paths;
        try {
          paths = await GFWeb.writeFiles(event.dataTransfer.files, '/web/drops/' + GFWeb.drops);
        } catch (error) {
          console.error('GUI.Forms: reading the dropped files failed', error);
          return;
        }
        const joined = stringToNewUTF8(paths.join('\n'));
        try {
          _gf_web_post_drop(position[0], position[1], joined, modifiers);
        } finally {
          _free(joined);
        }
      }, GFWeb.listenerOptions());
      }
      if (typeof ResizeObserver !== 'undefined') {
        GFWeb.observer = new ResizeObserver(() => GFWeb.postResize());
        GFWeb.observer.observe(canvas);
      } else {
        window.addEventListener('resize', () => GFWeb.postResize(), GFWeb.listenerOptions());
      }
      // What the browser shows of the canvas changes with the visual
      // viewport (zoom, keyboard, toolbars) and with page scrolling.
      if (window.visualViewport) {
        window.visualViewport.addEventListener('resize', () => GFWeb.postSafeInsets(), GFWeb.listenerOptions());
        window.visualViewport.addEventListener('scroll', () => GFWeb.postSafeInsets(), GFWeb.listenerOptions());
      }
      window.addEventListener('scroll', () => GFWeb.postSafeInsets(), GFWeb.listenerOptions({ passive: true }));
      GFWeb.watchScale();
      document.addEventListener('visibilitychange', () => {
        _gf_web_post_visibility(document.hidden ? 1 : 0);
        if (document.hidden) {
          // The main thread's own present waits for no animation frame
          // while hidden: the program waits for it.
          if (GFWeb.variant === GFWeb.LEGACY && Atomics.load(HEAPU32, GFWeb.frame >> 2) === 1) GFWeb.present();
          return;
        }
        // One display frame on return, so the first frame shown is current.
        if (GFWeb.presenterWorker && GFWeb.variant === GFWeb.PRESENTER) {
          GFWeb.presenterWorker.postMessage({ gfHost: 'tick' });
        } else {
          GFWeb.schedule();
        }
      }, GFWeb.listenerOptions());
      window.addEventListener('pagehide', () => _gf_web_post_close_page(), GFWeb.listenerOptions());
      // The user changed the browser's languages: the program reads them
      // again (gf_web_js_locale) and its windows hear of the change.
      window.addEventListener('languagechange', () => _gf_web_post_locale(), GFWeb.listenerOptions());
      GFWeb.hookClose();
    },
  },

  gf_web_js_attach__deps: ['$GFWeb'],
  gf_web_js_attach__proxy: 'sync',
  gf_web_js_attach: (frame, width, height, scale) => {
    const canvas = Module['guiFormsCanvas'] || document.getElementById('gui-forms-canvas');
    if (!canvas) throw new Error('GUI.Forms: no canvas (#gui-forms-canvas or Module.guiFormsCanvas)');
    GFWeb.canvas = canvas;
    GFWeb.frame = frame;
    // Who presents, written to the record for the program, which starts the
    // presenter (web_host.cpp); only the main thread's own present sets up
    // WebGL2 here.
    const variant = GFWeb.pageVariant(canvas);
    GFWeb.variant = variant;
    Atomics.store(HEAPU32, (frame + GFWeb.VARIANT) >> 2, variant);
    if (variant === GFWeb.LEGACY) {
      GFWeb.setUpGl();
      GFWeb.watchContext();
    }
    GFWeb.installTestHooks();
    GFWeb.listen();
    const box = canvas.getBoundingClientRect();
    HEAPF64[width >> 3] = Math.max(1, box.width);
    HEAPF64[height >> 3] = Math.max(1, box.height);
    HEAPF64[scale >> 3] = window.devicePixelRatio || 1;
    // The starting visibility, before any other record: a page that loads
    // hidden is occluded from the program's first turn.
    _gf_web_post_visibility(document.hidden ? 1 : 0);
    if (document.hasFocus()) GFWeb.input.focus({ preventScroll: true });
  },

  gf_web_js_request_present__deps: ['$GFWeb'],
  gf_web_js_request_present__proxy: 'async',
  gf_web_js_request_present: () => GFWeb.schedule(),

  // The presenter could not be started: the main thread presents.
  gf_web_js_present_on_page__deps: ['$GFWeb'],
  gf_web_js_present_on_page__proxy: 'sync',
  gf_web_js_present_on_page: () => {
    GFWeb.variant = GFWeb.LEGACY;
    GFWeb.setUpGl();
    GFWeb.watchContext();
  },

  // On the presenter's thread: no proxy.
  gf_web_js_presenter_start__deps: ['$GFWeb'],
  gf_web_js_presenter_start: (frame) => GFWeb.presenterStart(frame),

  gf_web_js_presenter_doorbell__deps: ['$GFWeb'],
  gf_web_js_presenter_doorbell: () => GFWeb.doorbell(),

  // The presenter listens: hand it the canvas (presenter, page-paced), or
  // show its bitmaps in a bitmaprenderer canvas (bitmap). Its messages
  // reach the page through a listener of its own on the worker.
  gf_web_js_presenter_ready__deps: ['$GFWeb', '$PThread'],
  gf_web_js_presenter_ready__proxy: 'sync',
  gf_web_js_presenter_ready: (frame, thread) => {
    const worker = PThread.pthreads[thread];
    if (!worker) throw new Error('GUI.Forms: the presenter has no worker');
    GFWeb.presenterWorker = worker;
    worker.addEventListener('message', GFWeb.pageMessage);
    GFWeb.variant = GFWeb.word(GFWeb.VARIANT);
    if (GFWeb.variant === GFWeb.BITMAP) {
      GFWeb.bitmapContext = GFWeb.canvas.getContext('bitmaprenderer');
      return;
    }
    const offscreen = GFWeb.canvas.transferControlToOffscreen();
    worker.postMessage({ gfHost: 'canvas', canvas: offscreen }, [offscreen]);
  },

  gf_web_js_want_frames__deps: ['$GFWeb'],
  gf_web_js_want_frames__proxy: 'async',
  gf_web_js_want_frames: (wanted) => {
    GFWeb.framesWanted = wanted !== 0;
    if (GFWeb.framesWanted) GFWeb.schedule();
  },

  gf_web_js_set_title__deps: ['$GFWeb', '$UTF8ToString'],
  gf_web_js_set_title__proxy: 'sync',
  gf_web_js_set_title: (title) => {
    document.title = UTF8ToString(title);
    if (GFWeb.input) GFWeb.input.setAttribute('aria-label', document.title || 'GUI.Forms');
  },

  gf_web_js_set_cursor__deps: ['$GFWeb'],
  gf_web_js_set_cursor__proxy: 'async',
  gf_web_js_set_cursor: (kind, hidden) => {
    // gui_forms::CursorKind, in order.
    const names = ['default', 'text', 'pointer', 'crosshair', 'ew-resize', 'ns-resize', 'wait', 'not-allowed',
                   'nwse-resize', 'nesw-resize'];
    const name = hidden ? 'none' : (names[kind] || 'default');
    if (GFWeb.cursor === name) return;
    GFWeb.cursor = name;
    GFWeb.canvas.style.cursor = name;
  },

  gf_web_js_pointer_capture__deps: ['$GFWeb'],
  gf_web_js_pointer_capture__proxy: 'async',
  gf_web_js_pointer_capture: (captured) => {
    // The canvas captures every press (listen); a release lets go.
    if (captured) return;
    const pointer = GFWeb.lastPointer;
    try {
      if (GFWeb.canvas.hasPointerCapture(pointer)) GFWeb.canvas.releasePointerCapture(pointer);
    } catch (error) {
    }
  },

  gf_web_js_write_clipboard__deps: ['$GFWeb', '$UTF8ToString'],
  gf_web_js_write_clipboard__proxy: 'sync',
  gf_web_js_write_clipboard: (text) => {
    const value = UTF8ToString(text);
    GFWeb.clipboard = value;
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(value).catch((error) => {
        console.warn('GUI.Forms: the browser refused the clipboard write; the copy stays within the page', error);
      });
    }
  },

  gf_web_js_place_input__deps: ['$GFWeb'],
  gf_web_js_place_input__proxy: 'async',
  gf_web_js_place_input: (x, y, width, height, editing) => {
    const input = GFWeb.input;
    if (!input) return;
    const canvas = GFWeb.canvas;
    input.style.left = (canvas.offsetLeft + x) + 'px';
    input.style.top = (canvas.offsetTop + y) + 'px';
    input.style.height = Math.max(1, height) + 'px';
    input.setAttribute('inputmode', editing ? 'text' : 'none');
    input.setAttribute('aria-readonly', editing ? 'false' : 'true');
  },

  gf_web_js_full_screen__deps: ['$GFWeb'],
  gf_web_js_full_screen__proxy: 'async',
  gf_web_js_full_screen: () => {
    const target = GFWeb.canvas.parentElement || GFWeb.canvas;
    if (document.fullscreenElement) {
      document.exitFullscreen().catch(() => {});
    } else if (target.requestFullscreen) {
      target.requestFullscreen().catch(() => {});
    }
  },

  // HostServices::open_url on the web: this tab, or a new one without an
  // opener. Synchronous, so it runs inside the press's transient activation.
  gf_web_js_open_url__deps: ['$UTF8ToString'],
  gf_web_js_open_url__proxy: 'sync',
  gf_web_js_open_url: (url, sameView) => {
    const address = UTF8ToString(url);
    try {
      if (sameView) {
        window.location.assign(address);
        return 1;
      }
      window.open(address, '_blank', 'noopener');
      // With noopener the browser returns null even when the tab opened.
      return 1;
    } catch (error) {
      return 0;
    }
  },

  gf_web_js_open_files__deps: ['$GFWeb', '$UTF8ToString'],
  gf_web_js_open_files__proxy: 'sync',
  gf_web_js_open_files: (request, accept, multiple) => {
    const filter = UTF8ToString(accept);
    const start = () => {
      const chooser = document.createElement('input');
      chooser.type = 'file';
      if (filter) chooser.accept = filter;
      chooser.multiple = multiple !== 0;
      let answered = false;
      chooser.addEventListener('change', async () => {
        if (answered) return;
        answered = true;
        try {
          const paths = await GFWeb.writeFiles(chooser.files, '/web/files/' + request);
          GFWeb.postDialog(request, paths.length > 0 ? 1 : 0, paths, '');
        } catch (error) {
          console.error('GUI.Forms: reading the chosen files failed', error);
          GFWeb.postDialog(request, 2, [], '');
        }
      });
      chooser.addEventListener('cancel', () => {
        if (answered) return;
        answered = true;
        GFWeb.postDialog(request, 0, [], '');
      });
      chooser.click();
    };
    GFWeb.withActivation('Choose file…', start, () => GFWeb.postDialog(request, 0, [], ''));
  },

  gf_web_js_save_file__deps: ['$GFWeb', '$UTF8ToString'],
  gf_web_js_save_file__proxy: 'sync',
  gf_web_js_save_file: (request, path, name, accept) => {
    const target = UTF8ToString(path);
    const suggested = UTF8ToString(name);
    const filter = UTF8ToString(accept);
    if (!window.showSaveFilePicker) {
      // A download: delivered when the program closes the file.
      GFWeb.saves.set(target, { name: suggested, handle: null });
      GFWeb.postDialog(request, 1, [target], '');
      return;
    }
    const start = () => {
      const options = { suggestedName: suggested };
      if (filter) {
        const extensions = filter.split(',');
        options.types = [{ description: 'Files', accept: { 'application/octet-stream': extensions } }];
      }
      window.showSaveFilePicker(options).then((handle) => {
        GFWeb.saves.set(target, { name: suggested, handle: handle });
        GFWeb.postDialog(request, 1, [target], '');
      }, (error) => {
        GFWeb.postDialog(request, error && error.name === 'AbortError' ? 0 : 2, [], '');
      });
    };
    GFWeb.withActivation('Save…', start, () => GFWeb.postDialog(request, 0, [], ''));
  },

  gf_web_js_choose_color__deps: ['$GFWeb'],
  gf_web_js_choose_color__proxy: 'sync',
  gf_web_js_choose_color: (request, rgb) => {
    const start = () => {
      const chooser = document.createElement('input');
      chooser.type = 'color';
      chooser.value = '#' + (rgb >>> 0).toString(16).padStart(6, '0').slice(-6);
      let answered = false;
      chooser.addEventListener('change', () => {
        if (answered) return;
        answered = true;
        GFWeb.postDialog(request, 1, [], chooser.value);
      });
      chooser.addEventListener('cancel', () => {
        if (answered) return;
        answered = true;
        GFWeb.postDialog(request, 0, [], '');
      });
      chooser.click();
    };
    GFWeb.withActivation('Choose colour…', start, () => GFWeb.postDialog(request, 0, [], ''));
  },

  // The user's locale as the browser gives it, as lines written to `buffer`
  // (at most `capacity` bytes with the terminator) for web_capabilities:
  // navigator.languages joined by ','; Intl's decimal and group separators;
  // the region of the first language (Intl.Locale.maximize); its first day
  // of the week (1 Monday .. 7 Sunday, Intl.Locale weekInfo) or empty.
  // Returns the bytes written, 0 when nothing could be read.
  gf_web_js_locale__deps: ['$stringToUTF8'],
  gf_web_js_locale__proxy: 'sync',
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

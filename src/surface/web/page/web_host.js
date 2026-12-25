// The browser host's page half (Emscripten --js-library; the program half
// is src/surface/web/application/web_host.cpp, over the neutral rules in
// src/host/web). Everything here runs on the browser's main
// thread: the program's calls (gf_web_js_*) are proxied to it, "sync" ones
// blocking the program's thread until they return. The page posts what
// happens back through the gf_web_post_* exports (web_page_exports.cpp)
// and presents the surface the program hands over in the present record
// (web_present.hpp, whose offsets are repeated below).
//
// Presentation is WebGL2 only (owner, 2026-10-27 and 2026-11-15): GUI.Forms'
// window manager composes every window into one surface on the CPU, and the
// page keeps one texture of it, uploads the damaged rectangles
// (premultiplied BGRA bytes, uploaded as RGBA and swizzled in the shader)
// and draws it over the canvas.

addToLibrary({
  $GFWeb__deps: ['$FS', '$IDBFS', '$stringToNewUTF8', '$UTF8ToString'],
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
    presentScheduled: false,
    framesWanted: false,
    // A frame handed over while the document was hidden is presented from
    // a timer: animation frames do not run then, and the program waits.
    input: null,
    composing: false,
    skipInput: false,
    pendingPaste: null,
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

    compile(type, source) {
      const gl = GFWeb.gl;
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      return shader;
    },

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
      // WebGL refuses views of a SharedArrayBuffer in some browsers: those
      // uploads go through an ordinary scratch copy.
      GFWeb.copyUploads = typeof SharedArrayBuffer !== 'undefined' && HEAPU8.buffer instanceof SharedArrayBuffer;
      GFWeb.readFramebuffer = gl.createFramebuffer();
      GFWeb.drawFramebuffer = gl.createFramebuffer();
      GFWeb.moveTexture = null;
      GFWeb.moveWidth = 0;
      GFWeb.moveHeight = 0;
      // A lost context gives up the surface: the program waits for no
      // present it held (activation 0), and composes everything again when
      // the context is back (activation 1).
      GFWeb.canvas.addEventListener('webglcontextlost', (event) => {
        event.preventDefault();
        _gf_web_post_activation(0);
      });
      GFWeb.canvas.addEventListener('webglcontextrestored', () => {
        GFWeb.texture = null;
        GFWeb.setUpGl();
        // The surface is composed again whole.
        _gf_web_post_activation(1);
      });
    },

    upload(texture, pixels, rowBytes, left, top, right, bottom) {
      const gl = GFWeb.gl;
      const width = right - left;
      const height = bottom - top;
      if (width <= 0 || height <= 0) return;
      gl.bindTexture(gl.TEXTURE_2D, texture);
      const first = pixels + top * rowBytes + left * 4;
      if (!GFWeb.copyUploads) {
        try {
          gl.pixelStorei(gl.UNPACK_ROW_LENGTH, rowBytes >> 2);
          gl.texSubImage2D(gl.TEXTURE_2D, 0, left, top, width, height, gl.RGBA, gl.UNSIGNED_BYTE, HEAPU8, first);
          gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
          return;
        } catch (error) {
          gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
          GFWeb.copyUploads = true;
        }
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

    present() {
      GFWeb.presentScheduled = false;
      const base = GFWeb.frame;
      if (Atomics.load(HEAPU32, base >> 2) !== 1) return;
      const gl = GFWeb.gl;
      const word = base >> 2;
      const width = HEAPU32[word + 1];
      const height = HEAPU32[word + 2];
      const pixels = HEAPU32[word + 3];
      const rowBytes = HEAPU32[word + 4];
      const rectCount = HEAPU32[word + 5];
      const moveCount = HEAPU32[word + (GFWeb.MOVE_COUNT >> 2)];
      if (GFWeb.canvas.width !== width) GFWeb.canvas.width = width;
      if (GFWeb.canvas.height !== height) GFWeb.canvas.height = height;
      let whole = false;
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
        whole = true;
      }
      if (whole) {
        GFWeb.upload(GFWeb.texture, pixels, rowBytes, 0, 0, width, height);
      } else {
        // The moves first, in order, on what the texture shows; then only
        // the exposed bands and the damage are uploaded.
        for (let move = 0; move < moveCount; ++move) {
          const m = (base + GFWeb.MOVES) / 4 + move * 6;
          GFWeb.applyMove(HEAP32[m], HEAP32[m + 1], HEAP32[m + 2], HEAP32[m + 3], HEAP32[m + 4], HEAP32[m + 5]);
        }
        for (let rect = 0; rect < rectCount; ++rect) {
          const r = (base + GFWeb.RECTS) / 4 + rect * 4;
          GFWeb.upload(GFWeb.texture, pixels, rowBytes, HEAP32[r], HEAP32[r + 1], HEAP32[r + 2], HEAP32[r + 3]);
        }
      }
      gl.viewport(0, 0, width, height);
      gl.useProgram(GFWeb.program);
      gl.uniform2f(GFWeb.uniforms.canvas, width, height);
      gl.uniform4f(GFWeb.uniforms.rect, 0, 0, width, height);
      gl.uniform1i(GFWeb.uniforms.mode, 0);
      gl.uniform1i(GFWeb.uniforms.opaque, 1);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, GFWeb.texture);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
      const drawn = performance.now();
      Atomics.store(HEAPU32, base >> 2, 0);
      // The program stamps the record on its own clock, less this age.
      _gf_web_post_presented(performance.now() - drawn);
    },

    tick(time) {
      GFWeb.presentScheduled = false;
      GFWeb.present();
      if (GFWeb.framesWanted) {
        // No frame record while a frame is in flight: the program draws
        // nothing until the presented record, which wakes it already.
        if (Atomics.load(HEAPU32, GFWeb.frame >> 2) !== 1) _gf_web_post_frame(time);
        GFWeb.schedule();
      }
    },

    schedule() {
      if (GFWeb.presentScheduled) return;
      GFWeb.presentScheduled = true;
      if (document.hidden) {
        setTimeout(() => GFWeb.tick(performance.now()), 0);
      } else {
        requestAnimationFrame(GFWeb.tick);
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
      const query = window.matchMedia('(resolution: ' + (window.devicePixelRatio || 1) + 'dppx)');
      query.addEventListener('change', () => { GFWeb.postResize(); GFWeb.watchScale(); }, { once: true });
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
      const input = document.createElement('textarea');
      input.className = 'gui-forms-input';
      input.setAttribute('autocomplete', 'off');
      input.setAttribute('autocapitalize', 'off');
      input.setAttribute('spellcheck', 'false');
      input.setAttribute('aria-hidden', 'true');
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
      });
      canvas.addEventListener('pointermove', (event) => GFWeb.pointer(0, event));
      canvas.addEventListener('pointerup', (event) => GFWeb.pointer(2, event));
      canvas.addEventListener('pointercancel', (event) => GFWeb.pointer(5, event));
      canvas.addEventListener('pointerenter', (event) => GFWeb.pointer(3, event));
      canvas.addEventListener('pointerleave', (event) => GFWeb.pointer(4, event));
      canvas.addEventListener('contextmenu', (event) => event.preventDefault());
      canvas.addEventListener('wheel', (event) => {
        const position = GFWeb.position(event);
        _gf_web_post_wheel(position[0], position[1], event.deltaX, event.deltaY, event.deltaMode,
                           GFWeb.modifiers(event));
        event.preventDefault();
      }, { passive: false });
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
      });
      input.addEventListener('keyup', (event) => {
        if (event.isComposing || event.keyCode === 229) return;
        GFWeb.flushPaste();
        GFWeb.postKey(false, event);
        if (!GFWeb.browserKeeps(event)) event.preventDefault();
      });
      input.addEventListener('input', (event) => {
        if (event.isComposing || GFWeb.composing) return;
        const text = input.value;
        input.value = '';
        if (GFWeb.skipInput) {
          GFWeb.skipInput = false;
          return;
        }
        if (text !== '') GFWeb.postString((pointer) => _gf_web_post_text(pointer, 0), text);
      });
      input.addEventListener('compositionstart', () => { GFWeb.composing = true; });
      input.addEventListener('compositionupdate', (event) => {
        GFWeb.postString((pointer) => _gf_web_post_text(pointer, 1), event.data || '');
      });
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
      });
      // The program writes the clipboard itself (navigator.clipboard), once
      // it has handled the key.
      input.addEventListener('copy', (event) => event.preventDefault());
      input.addEventListener('cut', (event) => event.preventDefault());
      input.addEventListener('paste', (event) => {
        const text = event.clipboardData ? event.clipboardData.getData('text/plain') : '';
        GFWeb.clipboard = text;
        GFWeb.postString(_gf_web_post_clipboard, text);
        GFWeb.flushPaste();
        event.preventDefault();
      });
      input.addEventListener('focus', () => _gf_web_post_focus(1));
      input.addEventListener('blur', () => _gf_web_post_focus(0));
      // A high-integrity build exports no drop entry (web_page_exports.cpp),
      // so the page takes no drops.
      if (typeof _gf_web_post_drop === 'function') {
      canvas.addEventListener('dragover', (event) => {
        event.preventDefault();
        if (event.dataTransfer) event.dataTransfer.dropEffect = 'copy';
      });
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
      });
      }
      if (typeof ResizeObserver !== 'undefined') {
        new ResizeObserver(() => GFWeb.postResize()).observe(canvas);
      } else {
        window.addEventListener('resize', () => GFWeb.postResize());
      }
      // What the browser shows of the canvas changes with the visual
      // viewport (zoom, keyboard, toolbars) and with page scrolling.
      if (window.visualViewport) {
        window.visualViewport.addEventListener('resize', () => GFWeb.postSafeInsets());
        window.visualViewport.addEventListener('scroll', () => GFWeb.postSafeInsets());
      }
      window.addEventListener('scroll', () => GFWeb.postSafeInsets(), { passive: true });
      GFWeb.watchScale();
      document.addEventListener('visibilitychange', () => {
        _gf_web_post_visibility(document.hidden ? 1 : 0);
        // A frame waiting for an animation frame is presented now.
        if (document.hidden && Atomics.load(HEAPU32, GFWeb.frame >> 2) === 1) GFWeb.present();
      });
      window.addEventListener('pagehide', () => _gf_web_post_close_page());
      // The user changed the browser's languages: the program reads them
      // again (gf_web_js_locale) and its windows hear of the change.
      window.addEventListener('languagechange', () => _gf_web_post_locale());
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
    GFWeb.setUpGl();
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

  gf_web_js_want_frames__deps: ['$GFWeb'],
  gf_web_js_want_frames__proxy: 'async',
  gf_web_js_want_frames: (wanted) => {
    GFWeb.framesWanted = wanted !== 0;
    if (GFWeb.framesWanted) GFWeb.schedule();
  },

  gf_web_js_set_title__deps: ['$UTF8ToString'],
  gf_web_js_set_title__proxy: 'sync',
  gf_web_js_set_title: (title) => { document.title = UTF8ToString(title); },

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

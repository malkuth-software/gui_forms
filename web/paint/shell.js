// The page shell's loader (docs/user/running-in-a-browser.md): cross-origin isolation,
// the program, its asset packs and its font groups, and the persistent home
// directory. Everything it loads is listed in page.json beside it.
//
// page.json:
// {
//   "program": "plan_paint.js",            the Emscripten output (its .wasm beside it)
//   "version": "2026.11.15-1",             appended to every URL (?v=), for caching
//   "compression": "br",                   every file below has a .br copy, which is
//                                          what the shell asks for (or omitted)
//   "arguments": [],                        passed to main
//   "persist": "/home/web_user",            an IndexedDB-backed directory, or omitted
//   "packs": [                              file_packager outputs (--js-output)
//     { "script": "assets.js", "required": true }
//   ],
//   "fonts": {
//     "required": [ { "script": "fonts-base.js", "group": "base" } ],
//     "lazy": [ { "script": "fonts-cjk.js", "group": "cjk", "sentinel": "/gui_forms/fonts/cjk.ok" } ]
//   }
// }
//
// Required packs and font groups load before main runs (the program's
// bundled interface fonts must be present when its first window opens);
// lazy font groups load afterwards, and the program hears of each
// (gf_web_post_fonts) once its sentinel file exists.
//
// The module starts first. A page whose script tag names the program
//   <script src="shell.js" data-program="plan_paint.js" data-version="..." data-compression="br"></script>
// has its module fetched and compiled (WebAssembly.compileStreaming) and its
// loader fetched the moment this script runs, in parallel with the isolation
// check, page.json and the packs; a page that names none starts both as soon
// as page.json arrives. The loader then instantiates the compiled module
// (Module.instantiateWasm) instead of fetching it itself, and no status
// callback is passed, so Emscripten's run() sets no status timers.
'use strict';

(function () {
  const declared = document.currentScript ? document.currentScript.dataset : {};
  const statusBox = document.getElementById('gui-forms-status');
  const statusText = document.getElementById('gui-forms-status-text');
  const progress = document.getElementById('gui-forms-progress');

  function setStatus(text) {
    statusText.textContent = text;
  }

  function fail(text) {
    statusBox.hidden = false;
    progress.hidden = true;
    statusText.className = 'gui-forms-error';
    statusText.textContent = text;
  }

  // SharedArrayBuffer needs a cross-origin isolated page. The server sends
  // COOP and COEP (.htaccess); where a proxy drops them, the service worker
  // adds them and the page reloads once under it.
  async function ensureIsolation() {
    if (self.crossOriginIsolated) return true;
    if (!('serviceWorker' in navigator)) return false;
    const reloaded = sessionStorage.getItem('gui-forms-coi-reload') === '1';
    if (reloaded) {
      sessionStorage.removeItem('gui-forms-coi-reload');
      return false;
    }
    try {
      await navigator.serviceWorker.register('coi-serviceworker.js', { scope: './' });
      await navigator.serviceWorker.ready;
    } catch (error) {
      console.error('GUI.Forms: the isolation service worker did not register', error);
      return false;
    }
    sessionStorage.setItem('gui-forms-coi-reload', '1');
    location.reload();
    return new Promise(() => {});
  }

  function loadScript(url) {
    return new Promise((resolve, reject) => {
      const script = document.createElement('script');
      script.src = url;
      script.async = false;
      script.onload = () => resolve();
      script.onerror = () => reject(new Error('cannot load ' + url));
      document.head.append(script);
    });
  }

  function versioned(url, version) {
    return version ? url + (url.includes('?') ? '&' : '?') + 'v=' + encodeURIComponent(version) : url;
  }

  // The URL a file is fetched at: its compressed copy where page.json
  // names the copies the build wrote ("compression": "br", the suffix), with
  // the version. The server sends the copy with the file's own type and that
  // Content-Encoding (.htaccess), so the browser hands the program the file
  // itself, and a cache that keeps files by their URL keeps the copy.
  function served(url, page) {
    const suffix = page.compression ? '.' + page.compression : '';
    return versioned(url + suffix, page.version || '');
  }

  // The program's module, compiled while its bytes arrive. A server that
  // sends the module without application/wasm refuses streaming; the bytes
  // are then compiled whole (the second fetch is the browser cache's).
  async function compileModule(url) {
    if (WebAssembly.compileStreaming) {
      try {
        return await WebAssembly.compileStreaming(fetch(url));
      } catch (error) {
        console.warn('GUI.Forms: streaming compile refused, compiling whole', error);
      }
    }
    const response = await fetch(url);
    if (!response.ok) throw new Error('cannot load ' + url);
    return WebAssembly.compile(await response.arrayBuffer());
  }

  // The module and the loader for `program` at `version`, started once:
  // the module compiling, the loader fetched by a preload (run later by
  // loadScript, from the same URL, so the browser uses what it fetched).
  let started = null;
  function startProgram(program, page) {
    const version = page.version || '';
    if (started && started.program === program && started.version === version) return started;
    const wasm = served(program.replace(/\.js$/, '') + '.wasm', page);
    const module = compileModule(wasm);
    // A refusal is reported when the loader asks for the module.
    module.catch(() => {});
    const preload = document.createElement('link');
    preload.rel = 'preload';
    preload.as = 'script';
    preload.href = served(program, page);
    document.head.append(preload);
    started = { program, version, module };
    return started;
  }
  if (declared.program && self.WebAssembly) {
    startProgram(declared.program, { version: declared.version || '', compression: declared.compression || '' });
  }

  // Waits for a lazy font group's sentinel file, then tells the program.
  function watchFontGroup(group) {
    let attempts = 0;
    const check = () => {
      attempts += 1;
      let present = false;
      try {
        present = Module.FS.analyzePath(group.sentinel).exists;
      } catch (error) {
        present = false;
      }
      if (present) {
        const name = Module.stringToNewUTF8(group.group);
        try {
          Module._gf_web_post_fonts(name);
        } finally {
          Module._free(name);
        }
        return;
      }
      if (attempts < 600) setTimeout(check, 100);
      else console.warn('GUI.Forms: the font group ' + group.group + ' did not arrive');
    };
    check();
  }

  function persist(path) {
    if (!path) return;
    let busy = false;
    const flush = () => {
      if (busy) return;
      busy = true;
      Module.FS.syncfs(false, (error) => {
        busy = false;
        if (error) console.warn('GUI.Forms: saving the home directory failed', error);
      });
    };
    setInterval(flush, 30000);
    document.addEventListener('visibilitychange', () => { if (document.hidden) flush(); });
    window.addEventListener('pagehide', flush);
  }

  async function start() {
    // page.json is read while the isolation is checked.
    const pageRequest = fetch('page.json', { cache: 'no-cache' }).then((response) => response.json());
    pageRequest.catch(() => {});
    if (!(await ensureIsolation())) {
      fail('This browser cannot run Plan Paint here: the page is not cross-origin isolated, which ' +
           'shared memory and threads need. Try a current Chrome, Edge, Firefox or Safari.');
      return;
    }
    if (!self.WebAssembly || !document.createElement('canvas').getContext('webgl2')) {
      fail('Plan Paint needs WebAssembly and WebGL2, which this browser does not offer.');
      return;
    }
    let page;
    try {
      page = await pageRequest;
    } catch (error) {
      fail('Plan Paint could not be loaded (page.json): ' + error.message);
      return;
    }
    const persistPath = page.persist || '';
    const fonts = page.fonts || {};
    // page.json names the program; a declaration that names another is
    // set aside.
    if (typeof page.program !== 'string' || !page.program) {
      fail('Plan Paint could not be loaded: page.json names no program');
      return;
    }
    const program = startProgram(page.program, page);
    let totalDependencies = 0;
    window.Module = {
      guiFormsCanvas: document.getElementById('gui-forms-canvas'),
      noInitialRun: true,
      locateFile: (path) => served(path, page),
      // The files the program fetches itself (request_page_file: its
      // translations, fallback faces), as the shell's own.
      gfPageFileUrl: (path) => served(path, page),
      print: (text) => console.log(text),
      printErr: (text) => console.error(text),
      // The module compiled above, instantiated with the loader's imports.
      instantiateWasm: (imports, receive) => {
        program.module.then((module) => WebAssembly.instantiate(module, imports).then((instance) => {
          receive(instance, module);
        })).catch((error) => fail('The program could not be loaded: ' + error.message));
        return {};
      },
      monitorRunDependencies: (left) => {
        totalDependencies = Math.max(totalDependencies, left);
        progress.value = totalDependencies === 0 ? 1 : (totalDependencies - left) / totalDependencies;
      },
      preRun: [() => {
        if (!persistPath) return;
        Module.FS.mkdirTree(persistPath);
        Module.FS.mount(Module.IDBFS, {}, persistPath);
        Module.addRunDependency('gui-forms-persist');
        Module.FS.syncfs(true, (error) => {
          if (error) console.warn('GUI.Forms: reading the home directory failed', error);
          Module.removeRunDependency('gui-forms-persist');
        });
      }],
      onRuntimeInitialized: () => {
        statusBox.hidden = true;
        persist(persistPath);
        Module.callMain(page.arguments || []);
        const lazy = fonts.lazy || [];
        for (const group of lazy) {
          loadScript(served(group.script, page)).then(() => watchFontGroup(group),
            (error) => console.warn('GUI.Forms: ' + error.message));
        }
      },
      onAbort: (reason) => fail('Plan Paint stopped: ' + reason),
    };
    try {
      setStatus('Loading…');
      // Pack loaders register their files with Module before the program
      // script runs (file_packager --js-output).
      for (const pack of page.packs || []) {
        if (pack.required !== false) await loadScript(served(pack.script, page));
      }
      for (const group of fonts.required || []) await loadScript(served(group.script, page));
      await loadScript(served(page.program, page));
      for (const pack of page.packs || []) {
        if (pack.required === false) loadScript(served(pack.script, page));
      }
    } catch (error) {
      fail('Plan Paint could not be loaded: ' + error.message);
    }
  }

  start();
})();

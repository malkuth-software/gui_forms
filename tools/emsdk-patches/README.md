# Patches to the pinned emsdk

GUI.Forms' web host is built with the emsdk release that
`cmake/emscripten.cmake` pins (`GUI_FORMS_EMSDK_VERSION`). This folder holds
GUI.Forms' changes to that release, one patch per change.

- Each patch is a unified diff against `upstream/emscripten`, with paths as
  `a/src/lib/libpthread.js` and `b/src/lib/libpthread.js` (applied with
  `-p1`), named `NNNN-what-it-changes.patch`. They are applied in name order.
- Each patch starts with a header: a few lines before the first `---` line
  saying what it changes, why, and what was measured. `patch` ignores them.
- `tools/web_ci.sh emsdk <emsdk-dir>` installs the release and applies the
  patches. It keeps a copy of each in `<emsdk-dir>/.gui-forms-patches/` and
  records their key there.
  - The key is the SHA-256 of the patches, concatenated in name order.
    With no patches it is `none`.
  - A folder that records another key has its patches taken out, last
    first, and these applied in their place.
  - Emscripten's cache is then cleared, since a patch under `system/`
    changes the libraries the cache holds.
- Every other `web_ci.sh` step refuses an emsdk whose key is not this
  checkout's, and so does the configure (`cmake/emscripten.cmake`). The
  CI's emsdk cache is keyed by the patches as well
  (`.github/workflows/web.yml`).
- Never patch an emsdk in place by hand: the next `web_ci.sh emsdk` cannot
  take a hand edit out, and a build on that folder links bytes no other
  machine links.

## Startup: what has been studied

These are release 7.0.3's serial steps at a page's start, read in
`src/preamble.js`, `src/postamble.js` and `src/lib/libpthread.js`. Each one
is now handled by a setting or by the page shell, so the folder holds no
patch.

| Step | Where | Handled by |
|------|-------|------------|
| The module's fetch starts only when the loader runs, after shell.js, page.json and the loader have each arrived | `createWasm`, `instantiateAsync` | The page shell compiles the module itself, at once (`web/paint/shell.js`, `Module.instantiateWasm`). A page that names its program in the script tag also preloads the module and the loader from its head. |
| `run()` waits on the `loading-workers` run dependency until every pool worker has instantiated the module | `PThread.initMainThread` | `-sPTHREAD_POOL_DELAY_LOAD=1`: main starts once its own worker has the module; the others keep loading. |
| Threads beyond the pool get workers made on demand, each fetching and parsing the loader and instantiating the module (150-220 ms each, measured) | `PThread.getNewWorker` | `-sPTHREAD_POOL_SIZE` at the program's thread count. |
| `setStatus` makes `run()` yield to a timer twice | `run()` | The shell passes no `setStatus`. |
| Each pool worker fetches and parses the loader again | `allocateUnusedWorker` | Not changed. The workers start at script load, in parallel with the module's compile, and the loader comes from the HTTP cache. |

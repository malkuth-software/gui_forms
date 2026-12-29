// The browser host's file bridge (src/surface/web/page/web_host.js):
// files dropped or chosen together whose names, and whose replacement
// names, are already taken each get a distinct new path, and the search
// for one always ends (a refusal past GFWeb.nameAttempts). Runs under
// Node with a fake file system: node tools/test_web_host_files.mjs
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(join(here, '..', 'src', 'surface', 'web', 'page', 'web_host.js'), 'utf8');

// web_host.js is an Emscripten JS library (--js-library): the library
// preprocessor replaces each {{{ expression }}} at link time with the
// expression's value, such as a struct field's offset. Each stands in an
// expression's place, so a number keeps the source what the link makes of
// it; nothing these checks run reads one.
function expandMacros(text) {
  return text.replace(/\{\{\{[^{}]*\}\}\}/g, '0');
}
function evaluates(text) {
  try {
    new Function('addToLibrary', expandMacros(text));
    return true;
  } catch (error) {
    if (error instanceof SyntaxError) return false;
    throw error;
  }
}
// The control: a macro expands, and a stray brace outside one still fails.
if (!evaluates('addToLibrary({ a: () => HEAPU32[({{{ C_STRUCTS.pthread.stack }}}) >> 2] });')) {
  throw new Error('a {{{ }}} macro in an expression did not expand');
}
if (evaluates('addToLibrary({ a: () => HEAPU32[({{{ C_STRUCTS.pthread.stack }}}) >> 2] }});')) {
  throw new Error('a stray brace outside a macro was not refused');
}

let library = null;
new Function('addToLibrary', expandMacros(source))((entries) => { library = entries; });
const GFWeb = library.$GFWeb;
globalThis.GFWeb = GFWeb;

// Ends a search that does not end: far past any bound the bridge keeps.
const lookupLimit = 100000;

function fakeFileSystem(taken) {
  const files = new Set(taken);
  let lookups = 0;
  return {
    files,
    mkdirTree() {},
    analyzePath(path) {
      if (++lookups > lookupLimit) throw new Error('the name search does not end');
      return { exists: files.has(path) };
    },
    writeFile(path) {
      if (files.has(path)) throw new Error('overwrote ' + path);
      files.add(path);
    },
  };
}

function file(name) {
  return { name, arrayBuffer: async () => new ArrayBuffer(1) };
}

let failures = 0;
function require(condition, message) {
  if (condition) return;
  console.error('test_web_host_files: ' + message);
  failures += 1;
}

async function distinctNames(names, taken, label) {
  globalThis.FS = fakeFileSystem(taken.map((name) => '/d/' + name));
  let paths = [];
  try {
    paths = await GFWeb.writeFiles(names.map(file), '/d');
  } catch (error) {
    require(false, label + ': ' + error.message);
    return;
  }
  require(paths.length === names.length, label + ': one path per file');
  require(new Set(paths).size === paths.length, label + ': every path is distinct');
  for (const path of paths) {
    require(!taken.includes(path.slice(3)), label + ': ' + path + ' was already taken');
  }
}

// The reported case: the name and its first replacement are taken.
await distinctNames(['same.png'], ['same.png', '0-same.png', '1-same.png'], 'first replacements taken');
// Several files of one name, each replacement taken in turn.
await distinctNames(['same.png', 'same.png', 'same.png', 'same.png'],
                    ['same.png', '0-same.png', '1-same.png', '2-same.png', '3-same.png'], 'one name, many files');
// A batch whose own replacement names collide with its later files.
await distinctNames(['a.png', 'a.png', '1-a.png', '2-a.png'], ['a.png'], 'replacements named in the batch');

// Every candidate taken: refused, and the search ends.
globalThis.FS = fakeFileSystem([]);
let lookups = 0;
FS.analyzePath = () => {
  if (++lookups > lookupLimit) throw new Error('the name search does not end');
  return { exists: true };
};
let refused = false;
try {
  await GFWeb.writeFiles([file('full.png')], '/d');
} catch (error) {
  refused = /no free name/.test(error.message);
  require(refused, 'refused for another reason: ' + error.message);
}
require(refused, 'a file with no free name is refused');

if (failures > 0) process.exit(1);
console.log('test_web_host_files: all tests passed');

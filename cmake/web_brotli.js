// Writes the brotli stream of one file, the bytes a server sends as
// Content-Encoding br: quality 11 and a 16 MiB window (lgwin 24), the
// largest a browser's decoder takes, with the file's size as the hint.
//   node web_brotli.js <file> <copy>
'use strict';
const fs = require('fs');
const zlib = require('zlib');
const source = process.argv[2];
const copy = process.argv[3];
if (!source || !copy) {
  console.error('usage: node web_brotli.js <file> <copy>');
  process.exit(2);
}
const bytes = fs.readFileSync(source);
const compressed = zlib.brotliCompressSync(bytes, {
  params: {
    [zlib.constants.BROTLI_PARAM_QUALITY]: 11,
    [zlib.constants.BROTLI_PARAM_LGWIN]: 24,
    [zlib.constants.BROTLI_PARAM_SIZE_HINT]: bytes.length,
  },
});
fs.writeFileSync(copy + '.part', compressed);
fs.renameSync(copy + '.part', copy);

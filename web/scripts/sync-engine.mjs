// Copies the Emscripten build (wasm/build.sh) and the native scenario digests into public/ so Vite serves and ships them.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const out = path.resolve(root, 'web', 'public');
fs.mkdirSync(path.join(out, 'engine'), { recursive: true });
let missing = 0;
for (const f of ['apex_engine.mjs', 'apex_engine.wasm']) {
  const src = path.join(root, 'wasm', 'dist', f);
  if (!fs.existsSync(src)) { console.error(`missing ${src}: run wasm/build.sh first`); missing++; continue; }
  fs.copyFileSync(src, path.join(out, 'engine', f));
}
fs.copyFileSync(path.join(root, 'wasm', 'engine.mjs'), path.join(out, 'engine', 'engine.mjs'));
const dig = path.join(root, 'wasm', 'dist', 'native_digests.txt');
if (fs.existsSync(dig)) fs.copyFileSync(dig, path.join(out, 'native_digests.txt'));
else console.warn('no wasm/dist/native_digests.txt (run wasm/compare.sh): the Verify page will say so');
process.exit(missing ? 1 : 0);

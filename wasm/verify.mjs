// Runs in Node against the real WebAssembly build. Usage: node wasm/verify.mjs [--digests]
//   (no flag)  API checks against the compiled engine
//   --digests  prints one line per seeded scenario, identical in format to the native apex_wasm_scenario tool
import createApexEngine from './dist/apex_engine.mjs';
import { createEngine } from './engine.mjs';

const E = await createEngine(createApexEngine);
if (process.argv.includes('--digests')) {
  for (const seed of [1, 42, 2024, 123456789]) for (const ops of [1000, 100000, 500000]) console.log(E.runScenarioRaw(seed, ops));
  process.exit(0);
}
let fails = 0, checks = 0;
const check = (c, msg) => { checks++; if (!c) { fails++; console.log('FAIL:', msg); } };

const s = E.newSession();
s.submit(0, 0, 1000000, 10); s.submit(0, 0, 1000000, 10);
let r = s.submit(1, 0, 990000, 15);
check(r.filled === 15 && r.resting === 0, 'filled 15');
check(r.trades[0].buy === 1 && r.trades[0].price === 1000000 && r.trades[0].qty === 10, 'FIFO: order 1 first, at the resting price');
check(r.trades[1].buy === 2 && r.trades[1].qty === 5, 'FIFO: order 2 partially');
r = s.submit(0, 1, 0, 100);
check(r.cancelled === 100 - r.filled, 'market remainder cancelled');
for (const [side, type, price, qty] of [[0, 0, 1000000, 0], [0, 0, 1000000, 1e7], [0, 0, 1.5, 10], [0, 0, NaN, 10], [0, 0, Infinity, 10], [2, 0, 1000000, 10], [0, 0, 2 ** 53, 10], [0, 0, -5, 10]])
  check(typeof s.submit(side, type, price, qty).error === 'string', `rejects ${[side, type, price, qty]}`);
check(typeof s.cancel(2 ** 53).error === 'string', 'rejects id beyond 2^53-1');
check(s.cancel(987654).cancelled === false, 'cancel of unknown id is false, not an error');
let snap = s.snapshot();
check(snap.invariants_ok === true, 'invariants hold');
s.reset(); snap = s.snapshot();
check(snap.order_count === 0 && snap.trade_count === 0, 'reset empties the session');
s.destroy();
check((() => { try { s.snapshot(); return false; } catch { return true; } })(), 'a destroyed session cannot be used');

// Two sessions do not influence each other.
const a = E.newSession(), b = E.newSession();
a.submit(0, 0, 1000000, 10);
check(a.snapshot().order_count === 1 && b.snapshot().order_count === 0, 'sessions are independent');
a.destroy(); b.destroy();

// Repeated create/destroy and reset must not grow memory without bound.
const before = E.memoryBytes();
for (let i = 0; i < 400; i++) { const t = E.newSession(); t.seedMarket(i, 300); t.reset(); t.seedMarket(i + 1, 300); t.destroy(); }
const after = E.memoryBytes();
console.log(`wasm memory before ${before} bytes, after ${after} bytes (400 sessions created, filled, reset and destroyed)`);
check(after <= before * 2, 'memory stays bounded');
console.log(`${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);

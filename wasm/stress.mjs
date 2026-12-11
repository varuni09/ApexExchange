// Stress, boundary and memory checks against the real WebAssembly build. Exit code 1 on any failure.
//   node wasm/stress.mjs
import createApexEngine from './dist/apex_engine.mjs';
import { createEngine } from './engine.mjs';

const E = await createEngine(createApexEngine);
const M = await createApexEngine();  // second instance: raw C interface, to prove handle safety below the JS wrapper
const raw = { create: M.cwrap('apex_create', 'number', []), destroy: M.cwrap('apex_destroy', null, ['number']),
  submit: M.cwrap('apex_submit', 'string', ['number', 'number', 'number', 'number', 'number']),
  snapshot: M.cwrap('apex_snapshot', 'string', ['number']), count: M.cwrap('apex_session_count', 'number', []) };

let failed = 0;
function check(name, ok, detail = '') {
  console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? '  (' + detail + ')' : ''}`);
  if (!ok) failed++;
}

// 1. Create / fill / destroy repeatedly: all sessions released, memory reaches a plateau.
let warm = 0;
for (let i = 1; i <= 200; i++) {
  const s = E.newSession();
  s.seedMarket(i, 3000);
  if (!s.snapshot().invariants_ok) { check(`invariants in cycle ${i}`, false); break; }
  s.destroy();
  if (i === 20) warm = E.memoryBytes();
}
check('all sessions released after 200 create/destroy cycles', E.sessionCount() === 0, `count=${E.sessionCount()}`);
check('memory plateaus (cycle 200 vs cycle 20)', E.memoryBytes() <= warm * 1.25, `${(warm / 1048576).toFixed(2)} -> ${(E.memoryBytes() / 1048576).toFixed(2)} MiB`);

// 2. Independence and determinism.
const a = E.newSession(), b = E.newSession();
a.seedMarket(7, 4000); b.seedMarket(7, 4000);
const sa = JSON.stringify(a.snapshot());
check('same seed gives the same snapshot in two sessions', sa === JSON.stringify(b.snapshot()));
a.submit(0, 1, 0, 1000);  // market buy, session a only
check('an order in one session does not change the other', JSON.stringify(b.snapshot()) === sa && JSON.stringify(a.snapshot()) !== sa);
a.reset(); a.seedMarket(7, 4000);
check('reset then the same seed reproduces the identical snapshot', JSON.stringify(a.snapshot()) === sa);
a.destroy(); b.destroy();

// 3. Limits.
const many = [];
let thrown = false;
try { for (let i = 0; i < 70; i++) many.push(E.newSession()); } catch { thrown = true; }
check('at most 64 live sessions; the 65th is refused', many.length === 64 && thrown, `got ${many.length}`);
many.forEach((s) => s.destroy());
check('limit recovers after destroying', E.sessionCount() === 0 && (() => { const s = E.newSession(); s.destroy(); return true; })());
const big = E.newSession();
for (let i = 0; i < 12; i++) big.seedMarket(100 + i, 5000);  // 12 calls x 5,000 ops (the per-call cap)
const snap = big.snapshot();
check('resting orders never exceed 5,000', snap.order_count <= 5000, `orders=${snap.order_count}`);
const tr = big.trades(0);
check('trade history stays within 10,000 while the total keeps counting', tr.trades.length <= 10000 && tr.last_seq > tr.trades.length, `kept=${tr.trades.length} total=${tr.last_seq}`);
check('invariants hold after 60,000 seeded operations in 12 calls', snap.invariants_ok === true);

// 4. Hostile input is refused with an error document and never crashes.
const bad = [[0, 0, NaN, 10], [0, 0, Infinity, 10], [0, 0, -Infinity, 10], [0, 0, 1.5, 10], [0, 0, -5, 10], [0, 0, 0, 10],
  [0, 0, 2 ** 53, 10], [0, 0, 1e300, 10], [0, 0, 1000000, 0], [0, 0, 1000000, -1], [0, 0, 1000000, 1.5], [0, 0, 1000000, 1e7],
  [2, 0, 1000000, 10], [-1, 0, 1000000, 10], [0, 2, 1000000, 10], [0, -1, 1000000, 10], [0.5, 0, 1000000, 10], [NaN, 0, 1000000, 10], [0, NaN, 1000000, 10], [1.0000001, 0, 1000000, 10]];
check('20 malformed submissions all rejected', bad.every(([sd, ty, p, q]) => typeof big.submit(sd, ty, p, q).error === 'string'));
check('cancel rejects bad ids', [NaN, Infinity, -1, 0, 1.5, 2 ** 53, 1e300].every((id) => typeof big.cancel(id).error === 'string'));
check('cancel of an unknown id is false, not an error', big.cancel(987654321).cancelled === false);
check('seed/scenario reject bad arguments', typeof big.seedMarket(-1, 10).error === 'string' && typeof big.seedMarket(1, 0).error === 'string' && typeof E.runScenarioRaw === 'function' && JSON.parse(E.runScenarioRaw(1, 0)).error !== undefined);
check('book still consistent after all the bad input', big.snapshot().invariants_ok === true);
big.destroy();
check('using a destroyed JS session throws', (() => { try { big.snapshot(); return false; } catch { return true; } })());

// 5. Raw C interface: stale and forged handles must return errors, never touch memory.
const h = raw.create();
raw.destroy(h); raw.destroy(h);
const stale = [h, 0, -1, 123456, 2147483647, -2147483648];
check('stale and forged handles give "invalid session handle" on the raw interface',
  stale.every((x) => raw.submit(x, 0, 0, 1000000, 1).includes('invalid session handle') && raw.snapshot(x).includes('invalid session handle')));
check('double destroy is harmless', raw.count() === 0);

// 6. Resets do not accumulate state or memory.
const r = E.newSession();
let m0 = 0;
for (let i = 0; i < 300; i++) { r.reset(); r.seedMarket(3, 2000); if (i === 30) m0 = E.memoryBytes(); }
check('300 resets: memory plateau', E.memoryBytes() <= m0 * 1.25, `${(m0 / 1048576).toFixed(2)} -> ${(E.memoryBytes() / 1048576).toFixed(2)} MiB`);
r.destroy();

console.log(failed === 0 ? '\nALL STRESS CHECKS PASSED' : `\n${failed} CHECK(S) FAILED`);
process.exit(failed === 0 ? 0 : 1);

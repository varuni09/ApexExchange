// Tests the real shipping Emscripten engine; missing artifacts are a failure.
import fs from 'node:fs';
import path from 'node:path';
import { beforeAll, describe, expect, it } from 'vitest';
import { GUIDE } from '../data/guide';
import { isFailure, type Engine, type Scenario } from '../lib/engine';

let E: Engine;
beforeAll(async () => {
  const dir = path.resolve(__dirname, '../../public/engine');
  const wrapper = await import(/* @vite-ignore */ path.join(dir, 'engine.mjs'));
  const factory = await import(/* @vite-ignore */ path.join(dir, 'apex_engine.mjs'));
  E = await wrapper.createEngine(factory.default) as Engine;
}, 30_000);

describe('real shipping engine', () => {
  it('every guided step matches price-time priority', () => {
    const s = E.newSession();
    try {
      for (const step of GUIDE) expect(step.expect(step.run(s)), step.title).toBeNull();
      const snap = s.snapshot();
      expect(snap.invariants_ok).toBe(true);
      expect(snap.trade_count).toBe(9);
      expect(snap.best_bid).toBe(985000); // 990000 was explicitly cancelled in step 6
      expect(snap.best_ask).toBe(1015000);
      expect(snap.order_count).toBe(2);
    } finally { s.destroy(); }
  });
  it('rejects invalid inputs and ignores the price of a market order', () => {
    const s = E.newSession();
    try {
      for (const [sd, ty, px, q] of [[0.5, 0, 1000, 1], [0, 0, 0, 1], [0, 0, 1000, 0], [0, 0, 1000, 1_000_001], [Number.NaN, 0, 1000, 1], [0, 2, 1000, 1]] as const) {
        expect(isFailure(s.submit(sd, ty, px, q)), `${sd},${ty},${px},${q}`).toBe(true);
      }
      const result = s.submit(0, 1, 5, 10);
      expect(isFailure(result)).toBe(false); // C++ normalizes market price to zero
      expect(result).toMatchObject({ filled: 0, resting: 0, cancelled: 10 });
      expect(s.snapshot().order_count).toBe(0);
      expect(E.info().abi).toBe(2);
    } finally { s.destroy(); }
  });
  it('keeps sessions independent and resets state', () => {
    const a = E.newSession(); const b = E.newSession();
    try {
      a.submit(0, 0, 1000000, 10);
      expect(a.snapshot().order_count).toBe(1);
      expect(b.snapshot().order_count).toBe(0);
      a.reset();
      expect(a.snapshot().order_count).toBe(0);
      expect(a.snapshot().trade_count).toBe(0);
    } finally { a.destroy(); b.destroy(); }
  });
  it('matches all 12 native scenarios, including the 500,000 operation runs', () => {
    const file = path.resolve(__dirname, '../../public/native_digests.txt');
    const natives = fs.readFileSync(file, 'utf8').split('\n').filter(Boolean).map((l) => JSON.parse(l) as Scenario);
    const expected = [1, 42, 2024, 123456789].flatMap(seed => [1000, 100000, 500000].map(ops => `${seed}/${ops}`));
    expect(natives.map(n => `${n.seed}/${n.ops}`)).toEqual(expected);
    for (const n of natives) {
      expect(n.invariants_ok).toBe(true);
      expect(JSON.parse(E.runScenarioRaw(n.seed, n.ops)), `${n.seed}/${n.ops}`).toEqual(n);
    }
  }, 120_000);
});

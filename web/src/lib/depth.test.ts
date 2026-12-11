import { describe, expect, it } from 'vitest';
import { cumulative, depthGeometry } from './depth';

const L = (price: number, qty: number) => ({ price, qty, orders: 1 });

describe('depth', () => {
  it('accumulates from the touch outward', () => {
    expect(cumulative([L(100, 5), L(99, 3), L(98, 2)]).map((p) => p.cum)).toEqual([5, 8, 10]);
  });
  it('respects the level limit', () => {
    expect(cumulative([L(3, 1), L(2, 1), L(1, 1)], 2)).toHaveLength(2);
  });
  it('returns null for an empty book and finite paths otherwise', () => {
    expect(depthGeometry([], [], 100, 50)).toBeNull();
    const g = depthGeometry([L(990, 10), L(980, 5)], [L(1010, 7), L(1020, 3)], 400, 120)!;
    expect(g.maxCum).toBe(15);
    expect(g.minPrice).toBe(980);
    expect(g.maxPrice).toBe(1020);
    for (const d of [g.bidPath, g.askPath]) { expect(d.startsWith('M ')).toBe(true); expect(d).not.toMatch(/NaN|Infinity/); }
  });
  it('handles a one-sided book', () => {
    const g = depthGeometry([L(990, 10)], [], 400, 120)!;
    expect(g.askPath).toBe('');
    expect(g.bidPath).not.toMatch(/NaN/);
  });
});

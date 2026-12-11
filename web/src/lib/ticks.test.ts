import { describe, expect, it } from 'vitest';
import { fmtTicks, parseQty, parseTicks, priceInputText } from './ticks';

describe('ticks', () => {
  it('formats integer ticks without floating point', () => {
    expect(fmtTicks(1001000)).toBe('100.1000');
    expect(fmtTicks(1)).toBe('0.0001');
    expect(fmtTicks(999999)).toBe('99.9999');
    expect(fmtTicks(0)).toBe('0.0000');
  });
  it('parses prices exactly and rejects junk', () => {
    expect(parseTicks('100.25')).toBe(1002500);
    expect(parseTicks('99')).toBe(990000);
    expect(parseTicks('0.0001')).toBe(1);
    for (const bad of ['', '0', '0.0000', '-1', '1e3', '1,5', '100.12345', 'abc', '1234567']) expect(parseTicks(bad), bad).toBeNull();
  });
  it('round-trips every tick of a dollar range', () => {
    for (let t = 1; t < 20000; t += 7) expect(parseTicks(fmtTicks(t))).toBe(t);
  });
  it('parses quantity as whole numbers 1..1,000,000', () => {
    expect(parseQty('10')).toBe(10);
    expect(parseQty('1000000')).toBe(1_000_000);
    for (const bad of ['', '0', '1000001', '1.5', '-3', 'x', '12345678']) expect(parseQty(bad), bad).toBeNull();
  });
  it('trims trailing zeros for the price input', () => {
    expect(priceInputText(999000)).toBe('99.90');
    expect(priceInputText(1001234)).toBe('100.1234');
    expect(priceInputText(1001230)).toBe('100.123');
  });
});

// Prices are integer ticks: 1 tick = $0.0001 (10,000 ticks per dollar), the same unit as Nasdaq ITCH and the C++ engine.
export const TICKS_PER_DOLLAR = 10_000;
export const MAX_QTY = 1_000_000;

/** 1001000 -> "100.1000" */
export function fmtTicks(t: number): string {
  const a = Math.abs(t);
  return `${t < 0 ? '-' : ''}${Math.trunc(a / TICKS_PER_DOLLAR)}.${String(a % TICKS_PER_DOLLAR).padStart(4, '0')}`;
}

/** "100.25" -> 1002500. Up to 6 integer digits and 4 decimals; anything else returns null. */
export function parseTicks(s: string): number | null {
  const m = /^(\d{1,6})(?:\.(\d{1,4}))?$/.exec(s.trim());
  if (!m) return null;
  const v = Number(m[1]) * TICKS_PER_DOLLAR + Number((m[2] ?? '').padEnd(4, '0'));
  return v >= 1 ? v : null;
}

/** Whole numbers from 1 to 1,000,000 only. */
export function parseQty(s: string): number | null {
  if (!/^\d{1,7}$/.test(s.trim())) return null;
  const n = Number(s.trim());
  return n >= 1 && n <= MAX_QTY ? n : null;
}

/** Text for the price input after clicking a ladder row: 999000 -> "99.90", 1001234 -> "100.1234". */
export function priceInputText(t: number): string {
  return fmtTicks(t).replace(/(\.\d\d)0{1,2}$/, '$1').replace(/(\.\d{3})0$/, '$1');
}

export function fmtInt(n: number): string {
  return Math.round(n).toLocaleString('en-US');
}

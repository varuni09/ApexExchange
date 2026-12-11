import { isFailure, type CancelOk, type EngineSession, type Failure, type SubmitOk } from '../lib/engine';

export type StepResult = SubmitOk | CancelOk | Failure;
export interface GuideStep {
  title: string;
  note: string;
  /** Sends real orders to the engine and returns exactly what it answered. */
  run: (s: EngineSession) => StepResult[];
  /** What price-time priority says must happen. Returns null when the engine's answer matches. */
  expect: (r: StepResult[]) => string | null;
  expectation: string;
}

const sub = (r: StepResult | undefined): SubmitOk | null => (r && !isFailure(r) && 'trades' in r ? r : null);

export const GUIDE: GuideStep[] = [
  {
    title: '1. Add resting orders',
    note: 'Four bids and three asks go into an empty book. No price crosses, so nothing trades.',
    expectation: 'No trades. 7 orders rest.',
    run: (s) => [[0, 0, 999000, 10], [0, 0, 999000, 10], [0, 0, 998000, 5], [0, 0, 995000, 20], [1, 0, 1001000, 10], [1, 0, 1002000, 10], [1, 0, 1015000, 20]].map((a) => s.submit(a[0]!, a[1]!, a[2]!, a[3]!)),
    expect: (r) => (r.length === 7 && r.every((x) => sub(x)?.trades.length === 0 && (sub(x)?.resting ?? 0) > 0) ? null : 'unexpected trades while building the book'),
  },
  {
    title: '2. FIFO priority and a partial fill',
    note: 'A sell for 15 at $99.90 meets two bids at the same price. The older order (#1) must fill completely first; #2 only partly.',
    expectation: 'Two trades at 99.9000: 10 with order #1, then 5 with order #2.',
    run: (s) => [s.submit(1, 0, 999000, 15)],
    expect: (r) => {
      const x = sub(r[0]);
      if (!x || x.trades.length !== 2) return 'expected exactly two trades';
      const [a, b] = x.trades as [typeof x.trades[number], typeof x.trades[number]];
      return a.buy === 1 && a.qty === 10 && b.buy === 2 && b.qty === 5 && a.price === 999000 && x.filled === 15 ? null : 'FIFO order or quantities differ from price-time priority';
    },
  },
  {
    title: '3. Trades happen at the resting price',
    note: 'A buy limit at $101.00 is willing to pay more than the best ask ($100.10), but the trade prints at the resting order\'s price.',
    expectation: 'One trade of 5 at 100.1000, not 101.0000.',
    run: (s) => [s.submit(0, 0, 1010000, 5)],
    expect: (r) => { const x = sub(r[0]); return x && x.trades.length === 1 && x.trades[0]!.price === 1001000 && x.trades[0]!.qty === 5 ? null : 'trade did not print at the resting price'; },
  },
  {
    title: '4. Sweeping levels, remainder rests',
    note: 'A buy for 30 at $101.00 takes the rest of the $100.10 level, then the $100.20 level. The $101.50 ask is above its limit, so 15 shares rest at $101.00.',
    expectation: 'Trades of 5 @ 100.1000 and 10 @ 100.2000; filled 15; resting 15.',
    run: (s) => [s.submit(0, 0, 1010000, 30)],
    expect: (r) => { const x = sub(r[0]); return x && x.filled === 15 && x.resting === 15 && x.trades.length === 2 && x.trades[0]!.price === 1001000 && x.trades[1]!.price === 1002000 ? null : 'sweep result differs'; },
  },
  {
    title: '5. A market order\'s remainder is cancelled',
    note: 'A market sell for 100 hits every bid it can reach, best price first. What finds no buyer is cancelled, never rested.',
    expectation: 'Filled 45 across four price levels, best bid first; cancelled 55; resting 0.',
    run: (s) => [s.submit(1, 1, 0, 100)],
    expect: (r) => {
      const x = sub(r[0]);
      if (!x || x.filled !== 45 || x.cancelled !== 55 || x.resting !== 0) return 'quantities differ';
      const px = x.trades.map((t) => t.price);
      return px.every((p, i) => i === 0 || p <= px[i - 1]!) ? null : 'levels were not taken best-first';
    },
  },
  {
    title: '6. Cancelling a resting order',
    note: 'Two new bids are placed and the first is cancelled by id. The second stays in the book.',
    expectation: 'Cancel of the first bid returns true; one of the two bids remains.',
    run: (s) => { const a = s.submit(0, 0, 990000, 10); const b = s.submit(0, 0, 985000, 10); const c = isFailure(a) ? a : s.cancel(a.id); return [a, b, c]; },
    expect: (r) => { const c = r[2]; return c && !isFailure(c) && 'cancelled' in c && c.cancelled ? null : 'cancel did not find the order'; },
  },
];

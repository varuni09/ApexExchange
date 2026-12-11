import type { Trade } from '../lib/engine';
import { fmtTicks } from '../lib/ticks';

export interface Burst { key: number; side: number; trades: Trade[] }

/** Floating ticket that replays the engine's fills one by one. Visual only: the tape and status line carry the same facts. */
export function FillBurst({ burst }: { burst: Burst | null }) {
  if (!burst) return null;
  const max = Math.max(...burst.trades.map((t) => t.qty));
  const total = burst.trades.reduce((n, t) => n + t.qty, 0);
  return (
    <div key={burst.key} aria-hidden="true" className="burst panel pointer-events-none fixed bottom-4 right-4 z-40 w-64 !p-4">
      <div className={`font-display text-lg font-semibold ${burst.side === 0 ? 'text-buy' : 'text-sell'}`}>{burst.side === 0 ? 'Bought' : 'Sold'} {total}</div>
      {burst.trades.slice(0, 6).map((t, i) => (
        <div key={t.seq} className="fill-row num mt-1.5 flex items-center gap-2 text-xs" style={{ animationDelay: `${i * 110}ms` }}>
          <span className="w-16">{fmtTicks(t.price)}</span>
          <span className={`h-1.5 rounded-full ${burst.side === 0 ? 'bg-buy' : 'bg-sell'}`} style={{ width: `${(t.qty / max) * 96}px` }} />
          <span className="ml-auto">{t.qty}</span>
        </div>
      ))}
      {burst.trades.length > 6 && <div className="mt-1.5 text-xs text-dim">and {burst.trades.length - 6} more fills</div>}
    </div>
  );
}

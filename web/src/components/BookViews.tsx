import { useId } from 'react';
import { depthGeometry } from '../lib/depth';
import type { Level, Snapshot, Trade } from '../lib/engine';
import { fmtTicks } from '../lib/ticks';

function Row({ l, side, max, onPick }: { l: Level; side: 'ask' | 'bid'; max: number; onPick?: (p: number) => void }) {
  const pct = Math.max(3, Math.round((100 * l.qty) / max));
  const col = side === 'ask' ? '255,107,125' : '56,211,160';
  // key includes qty: when a level changes the row remounts and the flash animation plays again.
  return (
    <tr key={`${l.price}:${l.qty}`} onClick={() => onPick?.(l.price)} className={`${onPick ? 'cursor-pointer' : ''} ${side === 'ask' ? 'animate-flashSell' : 'animate-flashBuy'}`}
        style={{ background: `linear-gradient(to left, rgba(${col},.20) ${pct}%, transparent ${pct}%)` }}>
      <td className={`num py-[3px] pl-2 text-left ${side === 'ask' ? 'text-sell' : 'text-buy'}`}>{fmtTicks(l.price)}</td>
      <td className="num px-2 text-right">{l.qty.toLocaleString('en-US')}</td>
      <td className="num pr-2 text-right text-dim">{l.orders}</td>
    </tr>
  );
}

export function Ladder({ snap, depth = 10, onPick }: { snap: Snapshot; depth?: number; onPick?: (price: number) => void }) {
  const asks = snap.asks.slice(0, depth);
  const bids = snap.bids.slice(0, depth);
  const max = Math.max(1, ...asks.map((l) => l.qty), ...bids.map((l) => l.qty));
  return (
    <table className="w-full text-[13px]" aria-label="Order book ladder">
      <thead><tr className="text-[11px] text-dim"><th className="pl-2 text-left font-medium">Price</th><th className="px-2 text-right font-medium">Qty</th><th className="pr-2 text-right font-medium">Orders</th></tr></thead>
      <tbody>
        {[...asks].reverse().map((l) => <Row key={`a${l.price}:${l.qty}`} l={l} side="ask" max={max} onPick={onPick} />)}
        <tr><td colSpan={3} className="border-y border-line py-1 text-center text-[12px] text-dim">{snap.spread == null ? 'no spread (one side empty)' : <>spread <b className="num text-ink">{fmtTicks(snap.spread)}</b></>}</td></tr>
        {bids.map((l) => <Row key={`b${l.price}:${l.qty}`} l={l} side="bid" max={max} onPick={onPick} />)}
        {asks.length + bids.length === 0 && <tr><td colSpan={3} className="py-6 text-center text-dim">Empty book. Send an order or add synthetic flow.</td></tr>}
      </tbody>
    </table>
  );
}

export function DepthChart({ snap, height = 150 }: { snap: Snapshot; height?: number }) {
  const gid = useId().replace(/:/g, '');
  const W = 400;
  const g = depthGeometry(snap.bids, snap.asks, W, height);
  if (!g) return <div className="grid place-items-center text-dim" style={{ height }}>No depth to draw yet</div>;
  return (
    <svg viewBox={`0 0 ${W} ${height + 18}`} className="w-full" role="img" aria-label="Cumulative market depth: bids in green, asks in red">
      <defs>
        <linearGradient id={`${gid}b`} x1="0" x2="0" y1="0" y2="1"><stop offset="0" stopColor="#38d3a0" stopOpacity=".55" /><stop offset="1" stopColor="#38d3a0" stopOpacity=".04" /></linearGradient>
        <linearGradient id={`${gid}a`} x1="0" x2="0" y1="0" y2="1"><stop offset="0" stopColor="#ff6b7d" stopOpacity=".55" /><stop offset="1" stopColor="#ff6b7d" stopOpacity=".04" /></linearGradient>
      </defs>
      {[0.25, 0.5, 0.75].map((f) => <line key={f} x1="0" x2={W} y1={height * f} y2={height * f} stroke="#26314a" strokeDasharray="3 4" />)}
      {g.bidPath && <path d={g.bidPath} fill={`url(#${gid}b)`} stroke="#38d3a0" strokeWidth="1.5" style={{ transition: 'd .35s ease' }} />}
      {g.askPath && <path d={g.askPath} fill={`url(#${gid}a)`} stroke="#ff6b7d" strokeWidth="1.5" style={{ transition: 'd .35s ease' }} />}
      <text x="2" y={height + 13} fill="#93a0ba" fontSize="10" className="num">{fmtTicks(g.minPrice)}</text>
      <text x={W - 2} y={height + 13} fill="#93a0ba" fontSize="10" textAnchor="end" className="num">{fmtTicks(g.maxPrice)}</text>
      <text x={W / 2} y="11" fill="#93a0ba" fontSize="10" textAnchor="middle">cumulative qty (max {g.maxCum.toLocaleString('en-US')})</text>
    </svg>
  );
}

export function TradeTape({ trades, max = 14 }: { trades: Trade[]; max?: number }) {
  if (trades.length === 0) return <div className="py-6 text-center text-dim">No trades yet.</div>;
  return (
    <table className="w-full text-[13px]" aria-label="Trade tape">
      <thead><tr className="text-[11px] text-dim"><th className="pl-2 text-left font-medium">#</th><th className="text-right font-medium">Price</th><th className="text-right font-medium">Qty</th><th className="pr-2 text-right font-medium">Buy / Sell id</th></tr></thead>
      <tbody>
        {trades.slice(0, max).map((t) => (
          <tr key={t.seq} className={t.aggressor === 'Buy' ? 'animate-flashBuy' : 'animate-flashSell'}>
            <td className="num py-[3px] pl-2 text-left text-dim">{t.seq}</td>
            <td className={`num text-right ${t.aggressor === 'Buy' ? 'text-buy' : 'text-sell'}`}>{fmtTicks(t.price)}</td>
            <td className="num text-right">{t.qty}</td>
            <td className="num pr-2 text-right text-dim">{t.buy} / {t.sell}</td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}

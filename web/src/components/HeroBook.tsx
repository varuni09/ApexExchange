import { useEffect, useRef, useState } from 'react';
import { useEngineState, useSession } from '../engine-context';
import { mulberry32 } from '../lib/prng';
import type { Snapshot, Trade } from '../lib/engine';
import { isFailure } from '../lib/engine';
import { fmtTicks } from '../lib/ticks';
import { DepthChart, Ladder, TradeTape } from './BookViews';
import { Stat } from './ui';

/** Live book on the landing page. JavaScript only picks random orders; every match happens in the C++ engine. */
export function HeroBook() {
  const session = useSession();
  const engineState = useEngineState();
  const [snap, setSnap] = useState<Snapshot | null>(null);
  const [trades, setTrades] = useState<Trade[]>([]);
  const [running, setRunning] = useState(true);
  const rng = useRef(mulberry32(2026));
  const mid = useRef(1_000_000);
  const sent = useRef(0);
  const [report, setReport] = useState('Send a market order and watch it sweep the book.');

  const fire = (side: 0 | 1, qty: number) => {
    if (!session) return;
    const res = session.submit(side, 1, 0, qty);
    if (isFailure(res)) { setReport('The engine rejected that order.'); return; }
    const filled = res.trades.reduce((n, t) => n + t.qty, 0);
    const levels = new Set(res.trades.map((t) => t.price)).size;
    const avg = filled ? res.trades.reduce((n, t) => n + t.price * t.qty, 0) / filled : 0;
    setReport(filled
      ? `${side === 0 ? 'Bought' : 'Sold'} ${filled} across ${levels} price level${levels === 1 ? '' : 's'}, average ${fmtTicks(Math.round(avg))}.`
      : 'Nothing to trade against.');
    setTrades((t) => [...res.trades.slice().reverse(), ...t].slice(0, 30));
    setSnap(session.snapshot());
  };

  useEffect(() => {
    if (!session) return;
    const r = rng.current;
    const place = (side: number, type: number, price: number, qty: number) => {
      const res = session.submit(side, type, price, qty);
      if (!isFailure(res)) { sent.current++; return res.trades; }
      return [];
    };
    for (let i = 1; i <= 8; i++) { place(0, 0, mid.current - i * 100, 20 + Math.floor(r() * 80)); place(1, 0, mid.current + i * 100, 20 + Math.floor(r() * 80)); }
    setSnap(session.snapshot());
  }, [session]);

  useEffect(() => {
    if (!session || !running) return;
    const r = rng.current;
    const id = setInterval(() => {
      const fresh: Trade[] = [];
      for (let k = 0; k < 2; k++) {
        const u = r();
        mid.current = Math.max(500_000, mid.current + (u < 0.14 ? -100 : u < 0.28 ? 100 : 0));
        const side = r() < 0.5 ? 0 : 1;
        const qty = 5 + Math.floor(r() * 60);
        const market = r() < 0.18;
        const off = Math.floor(r() * 8) - 1; // -1 crosses the touch a little
        const price = side === 0 ? mid.current - off * 100 : mid.current + off * 100;
        const res = session.submit(side, market ? 1 : 0, market ? 0 : Math.max(100, price), qty);
        if (!isFailure(res)) { sent.current++; fresh.push(...res.trades); }
      }
      let s = session.snapshot();
      if (s.order_count > 400) {
        session.reset();
        s = session.snapshot();
        setTrades([]);
      } else if (fresh.length) {
        setTrades((t) => [...fresh.reverse(), ...t].slice(0, 30));
      }
      setSnap(s);
    }, 650);
    return () => clearInterval(id);
  }, [session, running]);

  return (
    <div className="panel relative overflow-hidden">
      <div className="mb-3 flex flex-wrap items-center gap-2">
        <span className="flex items-center gap-2 text-[11px] font-semibold uppercase tracking-[.14em] text-dim"><span className="h-2 w-2 animate-pulseDot rounded-full bg-buy" />Live: C++ engine, running in this tab</span>
        <button className="btn ml-auto !px-2.5 !py-1 text-xs" onClick={() => setRunning((v) => !v)}>{running ? 'Pause' : 'Resume'}</button>
      </div>
      {!snap ? <div className="py-16 text-center text-dim">{engineState.status === 'error' ? `Engine unavailable: ${engineState.message}` : 'Starting the engine…'}</div> : (
        <>
          <div className="mb-3 flex flex-wrap gap-2">
            <Stat label="Best bid" value={snap.best_bid == null ? '–' : fmtTicks(snap.best_bid)} />
            <Stat label="Best ask" value={snap.best_ask == null ? '–' : fmtTicks(snap.best_ask)} />
            <Stat label="Resting" value={String(snap.order_count)} />
            <Stat label="Trades" value={String(snap.trade_count)} />
            <Stat label="Invariants" value={snap.invariants_ok ? 'OK' : 'VIOLATED'} tone={snap.invariants_ok ? 'ok' : 'bad'} />
          </div>
          <div className="mb-4 flex flex-wrap items-center gap-2">
            <button className="btn !border-buy/40 !text-buy" onClick={() => fire(0, 100)}>Buy 100</button>
            <button className="btn !border-sell/40 !text-sell" onClick={() => fire(1, 100)}>Sell 100</button>
            <button className="btn" onClick={() => fire(0, 500)}>Sweep 500</button>
            <p className="w-full text-xs text-dim" role="status">{report}</p>
          </div>
          <div className="grid gap-4 md:grid-cols-2">
            <div><Ladder snap={snap} depth={6} /></div>
            <div className="space-y-3"><DepthChart snap={snap} height={110} /><div className="max-h-[150px] overflow-hidden"><TradeTape trades={trades} max={5} /></div></div>
          </div>
        </>
      )}
    </div>
  );
}

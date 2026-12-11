import { useCallback, useEffect, useRef, useState } from 'react';
import { EngineGate, Callout, Stat } from '../components/ui';
import { FillBurst, type Burst } from '../components/FillBurst';
import { DepthChart, Ladder, TradeTape } from '../components/BookViews';
import { GUIDE, type StepResult } from '../data/guide';
import { useEngineState, useSession } from '../engine-context';
import { isFailure, type Snapshot, type Trade } from '../lib/engine';
import { mulberry32 } from '../lib/prng';
import { fmtInt, fmtTicks, parseQty, parseTicks, priceInputText } from '../lib/ticks';

function describe(r: StepResult): string {
  if (isFailure(r)) return r.error;
  if ('trades' in r) {
    const parts = [`order ${r.id}: filled ${r.filled}`, `resting ${r.resting}`];
    if (r.cancelled) parts.push(`cancelled ${r.cancelled}`);
    if (r.trades.length) parts.push(r.trades.map((t) => `${t.qty}@${fmtTicks(t.price)}`).join(', '));
    return parts.join(' · ');
  }
  return `cancel of order ${r.id}: ${r.cancelled ? 'cancelled' : 'not in the book'}`;
}

interface Done { index: number; results: StepResult[]; verdict: string | null }

export default function Terminal() {
  const st = useEngineState();
  return (
    <div className="mx-auto max-w-7xl px-4 pt-8">
      <div className="mb-6">
        <h1 className="text-2xl font-semibold tracking-tight sm:text-3xl">Terminal</h1>
        <p className="mt-2 max-w-3xl text-[14px] leading-relaxed text-dim">Every order you send is matched by the project&apos;s C++ <code className="num">OrderBook</code>, compiled to WebAssembly. This page contains no matching logic. Prices are integer ticks (1 tick = $0.0001). Data is synthetic.</p>
      </div>
      <EngineGate state={st}><TerminalBody /></EngineGate>
    </div>
  );
}

function TerminalBody() {
  const session = useSession();
  const [side, setSide] = useState(0);
  const [type, setType] = useState(0);
  const [price, setPrice] = useState('100.00');
  const [qty, setQty] = useState('10');
  const [snap, setSnap] = useState<Snapshot | null>(null);
  const [trades, setTrades] = useState<Trade[]>([]);
  const [raw, setRaw] = useState<unknown>(null);
  const [msg, setMsg] = useState<{ text: string; err: boolean }>({ text: '', err: false });
  const [done, setDone] = useState<Done[]>([]);
  const lastSeq = useRef(0);
  const [live, setLive] = useState(false);
  const [burst, setBurst] = useState<Burst | null>(null);
  const rng = useRef(mulberry32(11));

  const refresh = useCallback((resp?: unknown) => {
    if (!session) return;
    setSnap(session.snapshot());
    const t = session.trades(lastSeq.current);
    lastSeq.current = t.last_seq;
    if (t.trades.length) setTrades((old) => [...[...t.trades].reverse(), ...old].slice(0, 200));
    if (resp !== undefined) setRaw(resp);
  }, [session]);

  useEffect(() => { if (session) refresh(); }, [session, refresh]);

  const send = useCallback(() => {
    if (!session) return;
    const q = parseQty(qty);
    if (q == null) return setMsg({ text: 'Quantity must be a whole number from 1 to 1,000,000.', err: true });
    let p = 0;
    if (type === 0) {
      const t = parseTicks(price);
      if (t == null) return setMsg({ text: 'Price must look like 100.25 (up to 4 decimals, greater than zero).', err: true });
      p = t;
    }
    const r = session.submit(side, type, p, q);
    setMsg({ text: describe(r), err: isFailure(r) });
    if (!isFailure(r) && 'trades' in r && r.trades.length) setBurst({ key: Date.now(), side, trades: r.trades });
    refresh(r);
  }, [session, qty, price, side, type, refresh]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const t = e.target as HTMLElement | null;
      if (e.repeat || e.defaultPrevented || e.metaKey || e.ctrlKey || e.altKey || t?.closest('input, textarea, button, a, select, [contenteditable=true]')) return;
      if (e.key === 'b') setSide(0); else if (e.key === 's') setSide(1); else if (e.key === 'l') setType(0); else if (e.key === 'm') setType(1);
      else if (e.key === 'Enter') send();
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [send]);

  useEffect(() => {
    if (!burst) return;
    const id = setTimeout(() => setBurst(null), 3200);
    return () => clearTimeout(id);
  }, [burst]);

  // Random orders around the current mid. The C++ engine does all matching.
  useEffect(() => {
    if (!live || !session) return;
    const id = setInterval(() => {
      const r = rng.current;
      const s = session.snapshot();
      if (s.order_count > 400) { setLive(false); setMsg({ text: 'Live market paused: the book is full enough. Reset to start over.', err: false }); return; }
      const mid = s.best_bid != null && s.best_ask != null ? Math.round((s.best_bid + s.best_ask) / 200) * 100 : s.best_bid ?? s.best_ask ?? 1_000_000;
      const sd = r() < 0.5 ? 0 : 1;
      const market = r() < 0.15;
      const off = Math.floor(r() * 8) - 1;
      session.submit(sd, market ? 1 : 0, market ? 0 : Math.max(100, sd === 0 ? mid - off * 100 : mid + off * 100), 1 + Math.floor(r() * 60));
      refresh();
    }, 450);
    return () => clearInterval(id);
  }, [live, session, refresh]);

  const nudge = (cents: number) => setPrice((p) => priceInputText(Math.max(100, (parseTicks(p) ?? 1_000_000) + cents * 100)));

  const reset = () => {
    setLive(false); setBurst(null);
    if (!session) return;
    session.reset(); lastSeq.current = 0; setTrades([]); setDone([]); refresh({ ok: true }); setMsg({ text: 'Session reset.', err: false });
  };

  const runStep = () => {
    if (!session || done.length >= GUIDE.length) return;
    setLive(false);
    if (done.length === 0) { session.reset(); lastSeq.current = 0; setTrades([]); }
    const step = GUIDE[done.length]!;
    const results = step.run(session);
    setDone((d) => [...d, { index: d.length, results, verdict: step.expect(results) }]);
    refresh(results.length === 1 ? results[0] : results);
  };

  const cancel = (id: number) => { if (!session) return; const r = session.cancel(id); setMsg({ text: describe(r), err: isFailure(r) }); refresh(r); };

  if (!snap) return <div className="panel text-dim">Starting a session…</div>;
  const btn = (on: boolean, tone: 'buy' | 'sell' | 'plain') =>
    `btn flex-1 ${on ? (tone === 'buy' ? '!border-buy !bg-buy !text-[#04150c]' : tone === 'sell' ? '!border-sell !bg-sell !text-[#1c0706]' : '!border-accent !bg-[#223149]') : ''}`;

  return (
    <div className="grid gap-4 lg:grid-cols-[minmax(270px,320px)_minmax(320px,1fr)_minmax(290px,1fr)]">
      <div className="space-y-4">
        <section className="panel">
          <h2 className="h2">Order entry</h2>
          <div className="mb-2 flex gap-2"><button className={btn(side === 0, 'buy')} onClick={() => setSide(0)}>Buy</button><button className={btn(side === 1, 'sell')} onClick={() => setSide(1)}>Sell</button></div>
          <div className="mb-3 flex gap-2"><button className={btn(type === 0, 'plain')} onClick={() => setType(0)}>Limit</button><button className={btn(type === 1, 'plain')} onClick={() => setType(1)}>Market</button></div>
          <div className="mb-3 grid grid-cols-2 gap-2">
            <label className="text-[12px] text-dim">Price ($)<input className="input mt-1" inputMode="decimal" value={price} disabled={type === 1} onChange={(e) => setPrice(e.target.value)} onKeyDown={(e) => { if (e.key === 'Enter') send(); if (e.key === 'ArrowUp' || e.key === 'ArrowDown') { e.preventDefault(); nudge(e.key === 'ArrowUp' ? 1 : -1); } }} /></label>
            <label className="text-[12px] text-dim">Quantity<input className="input mt-1" inputMode="numeric" value={qty} onChange={(e) => setQty(e.target.value)} onKeyDown={(e) => e.key === 'Enter' && send()} /></label>
          </div>
          <div className="mb-3 grid grid-cols-4 gap-1.5">
            {['10', '50', '100', '500'].map((n) => <button key={n} className={`btn num !px-0 !py-1 ${qty === n ? '!border-accent !text-accent' : ''}`} aria-pressed={qty === n} onClick={() => setQty(n)}>{n}</button>)}
          </div>
          <button className="btn-primary w-full" onClick={send}>Send order</button>
          <div role="status" className={`mt-2 min-h-[2.6em] text-[12px] leading-snug ${msg.err ? 'text-sell' : 'text-dim'}`}>{msg.text}</div>
          <p className="mt-1 text-[11px] text-dim">Keys: <kbd>b</kbd> buy, <kbd>s</kbd> sell, <kbd>l</kbd> limit, <kbd>m</kbd> market, <kbd>Enter</kbd> send, arrow keys in the price box step one cent. Click a price in the book to use it.</p>
        </section>
        <section className="panel">
          <h2 className="h2">Session</h2>
          <button className={`btn mb-2 w-full ${live ? '!border-buy !text-buy' : ''}`} aria-pressed={live} onClick={() => setLive((v) => !v)}>{live ? 'Pause live market' : 'Start live market'}</button>
          <div className="flex gap-2">
            <button className="btn flex-1" onClick={() => { if (!session) return; const r = session.seedMarket(Math.floor(Math.random() * 1e9), 500); setMsg({ text: isFailure(r) ? r.error : `Added 500 synthetic operations (random seed), run by the engine. Resting: ${r.resting}`, err: isFailure(r) }); refresh(r); }}>Add synthetic flow</button>
            <button className="btn flex-1" onClick={reset}>Reset</button>
          </div>
          <p className="mt-2 text-[11px] leading-relaxed text-dim">Limits enforced in C++: 5,000 resting orders, quantity up to 1,000,000, price $0.0001 to $100,000, last 10,000 trades kept.</p>
        </section>
        <section className="panel">
          <h2 className="h2">Guided demonstration</h2>
          <p className="mb-3 text-[12px] leading-relaxed text-dim">Each step sends real orders, then compares the engine&apos;s answer with what price-time priority requires.</p>
          <div className="mb-3 flex gap-2">
            <button className="btn-primary flex-1" onClick={runStep} disabled={done.length >= GUIDE.length}>{done.length === 0 ? 'Start' : done.length >= GUIDE.length ? 'Finished' : 'Next step'}</button>
            {done.length > 0 && <button className="btn" onClick={reset}>Restart</button>}
          </div>
          <ol className="space-y-2">
            {done.map((d) => {
              const g = GUIDE[d.index]!;
              return (
                <li key={d.index} className="animate-floatIn rounded-lg border border-line bg-bg/60 p-2.5 text-[12px] leading-relaxed">
                  <div className="flex items-start justify-between gap-2"><b>{g.title}</b><span className={`shrink-0 rounded px-1.5 text-[11px] font-semibold ${d.verdict ? 'bg-sell/20 text-sell' : 'bg-buy/15 text-buy'}`}>{d.verdict ? 'differs' : 'matches'}</span></div>
                  <div className="mt-1 text-dim">{g.note}</div>
                  <div className="mt-1.5 text-dim"><span className="text-ink/80">Required:</span> {g.expectation}</div>
                  <div className="mt-1 num break-words text-[11px] text-dim"><span className="font-sans text-ink/80">Engine said:</span> {d.results.map(describe).join(' | ')}</div>
                  {d.verdict && <div className="mt-1 text-sell">{d.verdict}</div>}
                </li>
              );
            })}
          </ol>
        </section>
      </div>

      <div className="space-y-4">
        <section className="panel">
          <div className="mb-3 flex flex-wrap gap-2">
            <Stat label="Best bid" value={snap.best_bid == null ? '–' : fmtTicks(snap.best_bid)} />
            <Stat label="Best ask" value={snap.best_ask == null ? '–' : fmtTicks(snap.best_ask)} />
            <Stat label="Spread" value={snap.spread == null ? '–' : fmtTicks(snap.spread)} />
            <Stat label="Resting" value={fmtInt(snap.order_count)} />
            <Stat label="Trades" value={fmtInt(snap.trade_count)} />
            <Stat label="Invariants" value={snap.invariants_ok ? 'OK' : 'VIOLATED'} tone={snap.invariants_ok ? 'ok' : 'bad'} />
          </div>
          <h2 className="h2">Order book</h2>
          <Ladder snap={snap} depth={12} onPick={(p) => { setType(0); setPrice(priceInputText(p)); }} />
        </section>
        <section className="panel"><h2 className="h2">Market depth</h2><DepthChart snap={snap} /></section>
        <section className="panel">
          <h2 className="h2">Resting orders (oldest first within a price)</h2>
          <div className="max-h-64 overflow-auto">
            <table className="w-full text-[13px]">
              <thead><tr className="text-[11px] text-dim"><th className="pl-2 text-left font-medium">ID</th><th className="text-left font-medium">Side</th><th className="text-right font-medium">Price</th><th className="text-right font-medium">Qty</th><th /></tr></thead>
              <tbody>
                {snap.orders.slice(0, 80).map((o) => (
                  <tr key={o.id} className="border-t border-line/50">
                    <td className="num py-1 pl-2">{o.id}</td><td className={o.side === 'Buy' ? 'text-buy' : 'text-sell'}>{o.side}</td>
                    <td className="num text-right">{fmtTicks(o.price)}</td><td className="num text-right">{o.qty}</td>
                    <td className="pr-1 text-right"><button className="rounded border border-line px-2 text-[11px] text-dim hover:border-sell hover:text-sell" onClick={() => cancel(o.id)}>cancel</button></td>
                  </tr>
                ))}
              </tbody>
            </table>
            {snap.orders.length === 0 && <div className="py-4 text-center text-dim">No resting orders.</div>}
          </div>
        </section>
      </div>

      <div className="space-y-4">
        <section className="panel"><h2 className="h2">Trades (latest first)</h2><TradeTape trades={trades} max={16} /></section>
        <BrowserBench />
        <section className="panel">
          <h2 className="h2">Raw engine response</h2>
          <pre className="num max-h-56 overflow-auto whitespace-pre-wrap break-all text-[11px] leading-relaxed text-dim">{raw === null ? '(nothing sent yet)' : JSON.stringify(raw, null, 1)}</pre>
        </section>
      </div>
      <FillBurst burst={burst} />
    </div>
  );
}

function BrowserBench() {
  const st = useEngineState();
  const [state, setState] = useState<{ running: boolean; done: number; ops?: number; perSec?: number; micros?: number }>({ running: false, done: 0 });
  const N = 20_000;
  const run = () => {
    if (st.status !== 'ready' || state.running) return;
    const s = st.engine.newSession();
    const r = mulberry32(7);
    let mid = 1_000_000, sent = 0, busy = 0;
    setState({ running: true, done: 0 });
    const chunk = () => {
      const t0 = performance.now();
      for (let i = 0; i < 500 && sent < N; i++, sent++) {
        if (sent % 2000 === 0) s.reset(); // keeps the book under the 5,000-order session limit
        const u = r(); mid = Math.max(500_000, mid + (u < 0.1 ? -100 : u < 0.2 ? 100 : 0));
        const sd = r() < 0.5 ? 0 : 1, off = Math.floor(r() * 8) - 2, market = r() < 0.15;
        s.submit(sd, market ? 1 : 0, market ? 0 : Math.max(100, sd === 0 ? mid - off * 100 : mid + off * 100), 1 + Math.floor(r() * 80));
      }
      busy += performance.now() - t0;
      if (sent < N) { setState({ running: true, done: sent }); requestAnimationFrame(chunk); return; }
      s.destroy();
      setState({ running: false, done: N, ops: N, perSec: N / (busy / 1000), micros: (busy * 1000) / N });
    };
    requestAnimationFrame(chunk);
  };
  return (
    <section className="panel">
      <h2 className="h2">Speed in this browser</h2>
      <button className="btn w-full" onClick={run} disabled={state.running}>{state.running ? `Running… ${fmtInt(state.done)} / ${fmtInt(N)}` : `Run ${fmtInt(N)} orders`}</button>
      {state.perSec !== undefined && state.micros !== undefined && (
        <div className="mt-3 text-[13px]"><b className="num text-lg">{fmtInt(state.perSec)}</b> orders/s <span className="text-dim">(about {state.micros.toFixed(1)} µs per order)</span></div>
      )}
      <div className="mt-3"><Callout title="What this does not measure" tone="info">Each call crosses the JavaScript/WebAssembly boundary and returns JSON, so this is far below the native engine and varies by device and browser. The native engine&apos;s numbers are on the Performance page.</Callout></div>
    </section>
  );
}

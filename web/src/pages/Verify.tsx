import { useState } from 'react';
import { Callout, EngineGate } from '../components/ui';
import { useEngineState } from '../engine-context';
import type { Scenario } from '../lib/engine';
import { fmtInt } from '../lib/ticks';

interface Row { native: Scenario; wasm?: Scenario; same?: boolean }
const tick = () => new Promise<void>((r) => setTimeout(r, 0));

export default function Verify() {
  const st = useEngineState();
  const [rows, setRows] = useState<Row[] | null>(null);
  const [err, setErr] = useState('');
  const [busy, setBusy] = useState(false);
  const [big, setBig] = useState(false);

  const run = async () => {
    if (st.status !== 'ready' || busy) return;
    setBusy(true); setErr('');
    try {
      const res = await fetch(`${import.meta.env.BASE_URL}native_digests.txt`, { cache: 'no-store' });
      if (!res.ok) throw new Error('The native digests file was not published with this build.');
      const natives = (await res.text()).split('\n').filter(Boolean).map((l) => JSON.parse(l) as Scenario);
      const list: Row[] = natives.filter((n) => big || n.ops < 500_000).map((native) => ({ native }));
      setRows([...list]);
      for (const row of list) {
        await tick();
        const out = JSON.parse(st.engine.runScenarioRaw(row.native.seed, row.native.ops)) as Scenario;
        row.wasm = out;
        row.same = out.seed === row.native.seed && out.ops === row.native.ops && out.invariants_ok === true && row.native.invariants_ok === true && out.digest === row.native.digest && out.trades === row.native.trades && out.filled === row.native.filled && out.resting === row.native.resting;
        setRows([...list]);
      }
    } catch (e) { setErr(e instanceof Error ? e.message : String(e)); }
    setBusy(false);
  };
  const finished = rows?.filter((r) => r.wasm) ?? [];
  const allSame = rows != null && finished.length === rows.length && rows.length > 0 && rows.every((r) => r.same);
  const anyDiff = finished.some((r) => !r.same);

  return (
    <div className="mx-auto max-w-5xl px-4 pt-8">
      <h1 className="text-2xl font-semibold tracking-tight sm:text-3xl">Verify it yourself</h1>
      <p className="mt-2 max-w-3xl text-[14px] leading-relaxed text-dim">
        The same C++ source ran natively on the build server and was compiled to WebAssembly. Each seeded scenario below was run on both. This page re-runs them in <i>your</i> browser and compares every
        trade count, filled quantity, resting count and a hash of the whole trade stream and final book with the native result published with this build.
      </p>
      <div className="mt-6 flex flex-wrap items-center gap-3">
        <button className="btn-primary" disabled={busy || st.status !== 'ready'} onClick={run}>{busy ? 'Running…' : 'Run the comparison'}</button>
        <label className="flex items-center gap-2 text-[13px] text-dim"><input type="checkbox" checked={big} onChange={(e) => setBig(e.target.checked)} disabled={busy} /> include the 500,000-operation runs (a few seconds more)</label>
        {allSame && <span className="animate-floatIn rounded-full bg-buy/15 px-3 py-1 text-[13px] font-semibold text-buy">Identical: {rows!.length} of {rows!.length} scenarios</span>}
        {anyDiff && <span className="rounded-full bg-sell/15 px-3 py-1 text-[13px] font-semibold text-sell">MISMATCH found</span>}
      </div>
      <div className="mt-4"><EngineGate state={st}>{err && <Callout title="Could not compare">{err}</Callout>}</EngineGate></div>
      {rows && (
        <div className="panel mt-4 overflow-x-auto">
          <table className="w-full min-w-[640px] text-[13px]">
            <thead><tr className="text-left text-[11px] text-dim"><th className="p-2 font-medium">Seed</th><th className="p-2 text-right font-medium">Operations</th><th className="p-2 text-right font-medium">Trades</th><th className="p-2 text-right font-medium">Filled</th><th className="p-2 text-right font-medium">Resting</th><th className="p-2 font-medium">Native digest</th><th className="p-2 font-medium">Your browser</th></tr></thead>
            <tbody>
              {rows.map((r) => (
                <tr key={`${r.native.seed}-${r.native.ops}`} className="border-t border-line/60">
                  <td className="num p-2">{r.native.seed}</td><td className="num p-2 text-right">{fmtInt(r.native.ops)}</td><td className="num p-2 text-right">{fmtInt(r.native.trades)}</td>
                  <td className="num p-2 text-right">{fmtInt(r.native.filled)}</td><td className="num p-2 text-right">{fmtInt(r.native.resting)}</td>
                  <td className="num p-2 text-dim">{r.native.digest}</td>
                  <td className={`num p-2 ${r.wasm ? (r.same ? 'text-buy' : 'text-sell') : 'text-dim'}`}>{r.wasm ? `${r.wasm.digest} ${r.same ? '✓' : '✗'}` : '…'}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
      <div className="mt-6 grid gap-4 md:grid-cols-2">
        <Callout title="What a match proves" tone="info">For these seeds, the WebAssembly build and the native build produce the same trades in the same order and the same final book, bit for bit in the hash. A deploy is blocked if any scenario differs.</Callout>
        <Callout title="What it does not prove">It does not prove the matching rules are right (the reference-engine differential tests do that), and it covers 12 seeded scenarios, not every input. The scenario generator is part of the same C++ module.</Callout>
      </div>
    </div>
  );
}

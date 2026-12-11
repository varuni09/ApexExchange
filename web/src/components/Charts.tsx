import { useEffect, useState } from 'react';

const useMounted = () => { const [m, setM] = useState(false); useEffect(() => { const id = requestAnimationFrame(() => setM(true)); return () => cancelAnimationFrame(id); }, []); return m; };

export interface Bar { label: string; value: number; tone?: 'accent' | 'violet' | 'buy' | 'sell' | 'dim' }
const TONE: Record<NonNullable<Bar['tone']>, string> = { accent: 'bg-accent', violet: 'bg-violet', buy: 'bg-buy', sell: 'bg-sell', dim: 'bg-dim' };

/** Horizontal bars. `log` uses a log10 scale (labelled), for values spanning several orders of magnitude. */
export function HBars({ bars, format, log = false }: { bars: Bar[]; format: (n: number) => string; log?: boolean }) {
  const mounted = useMounted();
  const scale = (v: number) => (log ? Math.log10(Math.max(1, v)) : v);
  const max = Math.max(...bars.map((b) => scale(b.value)), 1);
  return (
    <div className="space-y-2.5" role="list">
      {bars.map((b) => (
        <div key={b.label} role="listitem">
          <div className="mb-1 flex justify-between gap-3 text-[12px]"><span className="text-dim">{b.label}</span><span className="num font-semibold">{format(b.value)}</span></div>
          <div className="h-2.5 overflow-hidden rounded-full bg-bg"><div className={`h-full rounded-full ${TONE[b.tone ?? 'accent']} transition-[width] duration-[900ms] ease-out`} style={{ width: mounted ? `${Math.max(1.5, (scale(b.value) / max) * 100)}%` : '0%' }} /></div>
        </div>
      ))}
      {log && <div className="text-[11px] text-dim">Bar lengths use a log scale: a bar twice as long is 10 times the value per step of the axis, not 2 times.</div>}
    </div>
  );
}

/** Grouped column chart: one group per category, one column per series. */
export function Columns({ categories, series, format, height = 190 }: { categories: string[]; series: { name: string; values: number[]; color: string }[]; format: (n: number) => string; height?: number }) {
  const mounted = useMounted();
  const [hover, setHover] = useState<string | null>(null);
  const max = Math.max(...series.flatMap((s) => s.values), 1);
  return (
    <div>
      <div className="mb-3 flex flex-wrap gap-4 text-[12px] text-dim">{series.map((s) => <span key={s.name} className="flex items-center gap-1.5"><span className="h-2.5 w-2.5 rounded-sm" style={{ background: s.color }} />{s.name}</span>)}</div>
      <div className="flex items-end gap-3" style={{ height }}>
        {categories.map((c, ci) => (
          <div key={c} className="flex flex-1 items-end justify-center gap-1" style={{ height: '100%' }}>
            {series.map((s) => {
              const v = s.values[ci] ?? 0;
              const key = `${s.name}:${c}`;
              return (
                <div key={s.name} className="relative flex-1" style={{ height: '100%' }} onMouseEnter={() => setHover(key)} onMouseLeave={() => setHover(null)}>
                  <div className="absolute bottom-0 w-full rounded-t-md transition-[height] duration-[900ms] ease-out" style={{ background: s.color, height: mounted ? `${Math.max(1, (v / max) * 100)}%` : '0%', opacity: hover && hover !== key ? 0.45 : 1 }} />
                  {hover === key && <div className="num absolute -top-6 left-1/2 z-10 -translate-x-1/2 whitespace-nowrap rounded bg-black/80 px-1.5 py-0.5 text-[11px]">{format(v)}</div>}
                </div>
              );
            })}
          </div>
        ))}
      </div>
      <div className="mt-2 flex gap-3">{categories.map((c) => <div key={c} className="num flex-1 text-center text-[11px] text-dim">{c}</div>)}</div>
    </div>
  );
}

/** Horizontal diverging bars around zero (negative to the left in red). */
export function Diverging({ rows, format }: { rows: { label: string; value: number; note?: string }[]; format: (n: number) => string }) {
  const mounted = useMounted();
  const max = Math.max(...rows.map((r) => Math.abs(r.value)), 1);
  return (
    <div className="space-y-2.5">
      {rows.map((r) => (
        <div key={r.label} className="grid grid-cols-[88px_1fr_auto] items-center gap-3 text-[12px]">
          <span className="num text-dim">{r.label}</span>
          <div className="relative h-3 rounded-full bg-bg"><div className="absolute left-1/2 top-0 h-full w-px bg-line" />
            <div className={`absolute top-0 h-full ${r.value < 0 ? 'rounded-l-full bg-sell' : 'rounded-r-full bg-buy'} transition-[width] duration-[900ms] ease-out`}
                 style={{ width: mounted ? `${(Math.abs(r.value) / max) * 50}%` : '0%', ...(r.value < 0 ? { right: '50%' } : { left: '50%' }) }} /></div>
          <span className="num whitespace-nowrap text-right"><b>{format(r.value)}</b>{r.note && <span className="text-dim"> {r.note}</span>}</span>
        </div>
      ))}
    </div>
  );
}

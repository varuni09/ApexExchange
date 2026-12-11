import { useEffect, useRef, useState, type ReactNode } from 'react';

export function Reveal({ children, delay = 0, className = '' }: { children: ReactNode; delay?: number; className?: string }) {
  const ref = useRef<HTMLDivElement>(null);
  const [shown, setShown] = useState(false);
  useEffect(() => {
    const el = ref.current;
    if (!el || typeof IntersectionObserver === 'undefined') { setShown(true); return; }
    const io = new IntersectionObserver(([e]) => { if (e?.isIntersecting) { setShown(true); io.disconnect(); } }, { threshold: 0.12 });
    io.observe(el);
    return () => io.disconnect();
  }, []);
  return (
    <div ref={ref} className={className} style={{ opacity: shown ? undefined : 0, animationDelay: `${delay}ms` }}>
      <div className={shown ? 'animate-floatIn' : ''} style={{ animationDelay: `${delay}ms` }}>{children}</div>
    </div>
  );
}

/** Counts up from 0 when scrolled into view. Pass a final value; formatting is the caller's job via `format`. */
export function CountUp({ to, ms = 1200, format = (n: number) => Math.round(n).toLocaleString('en-US') }: { to: number; ms?: number; format?: (n: number) => string }) {
  const ref = useRef<HTMLSpanElement>(null);
  const [v, setV] = useState(0);
  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const reduce = window.matchMedia?.('(prefers-reduced-motion: reduce)').matches;
    if (reduce || typeof IntersectionObserver === 'undefined') { setV(to); return; }
    let raf = 0;
    const io = new IntersectionObserver(([e]) => {
      if (!e?.isIntersecting) return;
      io.disconnect();
      const t0 = performance.now();
      const tick = (t: number) => {
        const p = Math.min(1, (t - t0) / ms);
        setV(to * (1 - Math.pow(1 - p, 3)));
        if (p < 1) raf = requestAnimationFrame(tick);
      };
      raf = requestAnimationFrame(tick);
    }, { threshold: 0.4 });
    io.observe(el);
    return () => { io.disconnect(); cancelAnimationFrame(raf); };
  }, [to, ms]);
  return <span ref={ref} className="num">{format(v)}</span>;
}

export function Stat({ label, value, tone }: { label: string; value: string; tone?: 'ok' | 'bad' }) {
  return (
    <span className="chip">
      {label}{' '}
      <b className={`num font-semibold ${tone === 'ok' ? 'text-buy' : tone === 'bad' ? 'text-sell' : 'text-ink'}`}>{value}</b>
    </span>
  );
}

export function Callout({ title, children, tone = 'warn' }: { title: string; children: ReactNode; tone?: 'warn' | 'info' }) {
  const c = tone === 'warn' ? 'border-warn/40 bg-warn/5' : 'border-accent/40 bg-accent/5';
  return (
    <div className={`rounded-xl border p-4 ${c}`}>
      <div className="mb-1 text-[11px] font-semibold uppercase tracking-[.14em] text-dim">{title}</div>
      <div className="text-[13px] leading-relaxed text-ink/90">{children}</div>
    </div>
  );
}

export function SectionTitle({ kicker, title, sub }: { kicker: string; title: string; sub?: string }) {
  return (
    <div className="mb-6">
      <div className="mb-2 text-[11px] font-semibold uppercase tracking-[.18em] text-accent">{kicker}</div>
      <h2 className="text-2xl font-semibold tracking-tight sm:text-3xl">{title}</h2>
      {sub && <p className="mt-2 max-w-3xl text-[14px] leading-relaxed text-dim">{sub}</p>}
    </div>
  );
}

export function EngineGate({ state, children }: { state: ReturnType<typeof import('../engine-context').useEngineState>; children: ReactNode }) {
  if (state.status === 'loading') return <div className="panel animate-pulseDot text-dim">Loading the WebAssembly engine…</div>;
  if (state.status === 'error') {
    return <Callout title="The engine failed to load">{state.message}. Build the module first (<code className="num">wasm/build.sh</code>) and run <code className="num">npm run dev</code> from <code className="num">web/</code>.</Callout>;
  }
  return <>{children}</>;
}

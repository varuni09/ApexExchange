import { Callout, SectionTitle } from '../components/ui';
import { Columns, Diverging, HBars } from '../components/Charts';
import { BATCH_CAP, GROUP_COMMIT, MACHINE, MM, QUEUE } from '../data/results';
import { fmtInt } from '../lib/ticks';

const REPO = 'https://github.com/varuni09/ApexExchange/blob/main/';
const Src = ({ path }: { path: string }) => <a className="text-accent underline-offset-2 hover:underline" href={REPO + path.split(',')[0]!.split(' ')[0]} target="_blank" rel="noreferrer">{path}</a>;
const compact = (n: number) => (n >= 1e6 ? `${(n / 1e6).toFixed(n >= 1e8 ? 0 : 1)}M` : n >= 1e3 ? `${(n / 1e3).toFixed(0)}k` : String(n));
const ns = (n: number) => (n >= 1000 ? `${(n / 1000).toFixed(n >= 10000 ? 1 : 2)} µs` : `${n} ns`);
const Caveats = ({ items }: { items: string[] }) => <ul className="mt-4 list-disc space-y-1.5 pl-5 text-[12px] leading-relaxed text-dim">{items.map((c) => <li key={c}>{c}</li>)}</ul>;

export default function Performance() {
  return (
    <div className="mx-auto max-w-6xl px-4 pt-8">
      <SectionTitle kicker="Performance" title="Measured, with the limits next to each number" sub={`Every figure comes from a committed raw file. One machine for all of it: ${MACHINE}. These are medians over repeated runs, not best cases, and each panel lists what it does not show.`} />
      <div className="mb-6"><Callout title="Read this first" tone="info">WSL2 has a virtualised CPU topology and a virtual disk, so absolute numbers are not representative of bare-metal servers, and fsync costs are specific to this setup. Hardware counters (cache and branch misses) were not available. Treat ratios within one experiment as the finding, not the absolute values.</Callout></div>

      <div className="grid gap-5 lg:grid-cols-2">
        <section className="panel">
          <h2 className="h2">SPSC ring buffer vs mutex + condvar queue</h2>
          <p className="mb-4 text-[13px] text-dim">Same capacity, same workload. Throughput (items/s, pinned CPUs):</p>
          <HBars format={compact} log bars={[{ label: 'lock-free SPSC ring', value: QUEUE.rows[0]!.spsc, tone: 'accent' }, { label: 'mutex + condition variable', value: QUEUE.rows[0]!.mutex, tone: 'dim' }]} />
          <p className="mb-3 mt-6 text-[13px] text-dim">One-way hand-off latency (lower is better):</p>
          <HBars format={ns} log bars={QUEUE.latency.flatMap((r) => [{ label: `SPSC ${r.label}`, value: r.spsc, tone: 'accent' as const }, { label: `mutex ${r.label}`, value: r.mutex, tone: 'dim' as const }])} />
          <Caveats items={QUEUE.caveats} />
          <div className="mt-3 text-[11px] text-dim">Source: <Src path={QUEUE.source} /></div>
        </section>

        <section className="panel">
          <h2 className="h2">Group commit: one fdatasync per read cycle</h2>
          <p className="mb-4 text-[13px] text-dim">Commands acknowledged per second, only after the journal write. The sync cost (about 1.7 ms here) is shared by every command in a window.</p>
          <HBars format={fmtInt} log bars={GROUP_COMMIT.rows.map((r, i) => ({ label: r.label, value: r.value, tone: i === 0 ? ('sell' as const) : i === GROUP_COMMIT.rows.length - 1 ? ('dim' as const) : ('buy' as const) }))} />
          <Caveats items={GROUP_COMMIT.caveats} />
          <div className="mt-3 text-[11px] text-dim">Source: <Src path={GROUP_COMMIT.source} /></div>
        </section>

        <section className="panel lg:col-span-2">
          <h2 className="h2">Journal-thread batch cap (pipeline mode), client window 1024</h2>
          <p className="mb-4 max-w-3xl text-[13px] text-dim">Commands per second as the journal thread&apos;s batch cap grows, in two sessions on the same machine. For comparison, the server-thread group-commit mode measured in the two sessions: <b className="num">{fmtInt(BATCH_CAP.original.groupCommit)}</b> (first session) and <b className="num">{fmtInt(BATCH_CAP.rerun.groupCommit)}</b> (rerun) cmds/s.</p>
          <Columns categories={BATCH_CAP.caps.map((c) => `cap ${c}`)} format={fmtInt}
            series={[{ name: 'first session (journal v1, 3 runs)', values: BATCH_CAP.original.pipeline, color: '#6ab0ff' }, { name: 'rerun (journal v2, 5 runs)', values: BATCH_CAP.rerun.pipeline, color: '#9b8cff' }]} />
          <Caveats items={BATCH_CAP.caveats} />
          <div className="mt-3 text-[11px] text-dim">Source: <Src path={BATCH_CAP.source} /></div>
        </section>

        <section className="panel lg:col-span-2">
          <h2 className="h2">Strategy sandbox: market-maker half-spread sweep (synthetic flow)</h2>
          <p className="mb-4 max-w-3xl text-[13px] text-dim">Median final equity over 20 seeds, in millions of ticks (10,000 ticks = $1). The number after each bar is how many of the 20 seeds ended profitable.</p>
          <Diverging format={(n) => `${n.toFixed(1)}M`} rows={MM.rows.map((r) => ({ label: `${r.half} ticks`, value: r.median, note: `${r.profitable}/20 profitable` }))} />
          <Caveats items={MM.caveats} />
          <div className="mt-3 text-[11px] text-dim">Source: <Src path={MM.source} /></div>
        </section>
      </div>
    </div>
  );
}

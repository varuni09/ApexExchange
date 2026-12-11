import { useState } from 'react';
import { SectionTitle } from '../components/ui';

interface Node { id: string; label: string; x: number; y: number; w: number; tone: 'core' | 'io' | 'verify' | 'web'; what: string; files: string[]; tests: string }
const N: Node[] = [
  { id: 'clients', label: 'Trading clients', x: 20, y: 30, w: 130, tone: 'io', what: 'Simulated clients send length-prefixed binary frames over localhost TCP and read acknowledgements and trades.', files: ['apps/trading_client/', 'apps/pipeline_client/', 'include/apex/networking/wire.hpp'], tests: 'Wire and server integration tests, including one-byte-at-a-time frames and malformed headers.' },
  { id: 'server', label: 'epoll TCP server', x: 200, y: 30, w: 150, tone: 'io', what: 'Single-threaded epoll loop. Decodes frames, journals each command before applying it, and only acknowledges after the journal write (and, in group-commit or pipeline mode, after the covering fdatasync).', files: ['src/networking/server.cpp', 'include/apex/networking/server.hpp'], tests: 'Server tests, group-commit tests, real-process kill -9 script.' },
  { id: 'journal', label: 'Journal thread + SPSC queue', x: 200, y: 140, w: 170, tone: 'io', what: 'Optional pipeline mode: the server thread pushes commands into a lock-free SPSC ring; a journal thread appends, runs one fdatasync per drained batch, and publishes a durable counter that releases acks.', files: ['include/apex/concurrency/spsc_queue.hpp', 'include/apex/concurrency/journal_pipeline.hpp'], tests: 'Unit tests under ASan, UBSan and TSan; failure injection; real-journal kill -9 test.' },
  { id: 'book', label: 'OrderBook (C++20)', x: 420, y: 30, w: 150, tone: 'core', what: 'Price-time-priority matching on integer ticks. Limit and market orders, partial fills, cancellation, and an invariant checker (not crossed, no empty levels, index agrees with levels).', files: ['include/apex/orderbook/order_book.hpp', 'src/orderbook/order_book.cpp'], tests: 'Unit tests and randomized differential tests against the reference engine.' },
  { id: 'ref', label: 'Reference engine', x: 420, y: 140, w: 150, tone: 'verify', what: 'A deliberately simple implementation used only to check the optimized book, trade by trade and book by book, on seeded random streams.', files: ['include/apex/matching/reference_engine.hpp', 'tests/differential/'], tests: 'Differential tests with reproducible seeds.' },
  { id: 'disk', label: 'Journal + snapshots', x: 20, y: 140, w: 150, tone: 'io', what: 'Append-only journal with CRC per record and a CRC over the header (format v2), atomic snapshots, and recovery from snapshot plus journal tail.', files: ['include/apex/persistence/', 'src/persistence/'], tests: 'Recovery tests, torn-tail and corruption tests, 4,000-pattern property test.' },
  { id: 'itch', label: 'ITCH parser + replay', x: 20, y: 250, w: 170, tone: 'io', what: 'Nasdaq TotalView-ITCH 5.0 parser with bounds-checked decoding, and a replay order book that reconstructs depth from recorded messages (supported message types only).', files: ['include/apex/marketdata/', 'include/apex/replay/'], tests: 'Parser unit tests, random-bytes fuzz test, replay and snapshot tests.' },
  { id: 'udp', label: 'UDP market-data feed', x: 230, y: 250, w: 170, tone: 'io', what: 'Packet codec, gap detector, heartbeats and retransmit requests with a bounded history, over loopback UDP with fault injection.', files: ['include/apex/networking/md_feed.hpp', 'include/apex/networking/md_session.hpp', 'include/apex/networking/md_udp.hpp'], tests: 'Codec, gap, session and UDP recovery tests under 10% drop, 5% duplication, 10% reordering.' },
  { id: 'wasm', label: 'WebAssembly build (this site)', x: 440, y: 250, w: 150, tone: 'web', what: 'Only order.cpp and order_book.cpp are compiled to WebAssembly, behind a small C interface with range-checked inputs and integer session handles. The website contains no matching logic.', files: ['wasm/apex_wasm.cpp', 'wasm/engine.mjs', 'wasm/build.sh'], tests: '86 native checks (also under ASan/UBSan), 19 module checks, 19 stress checks, and native-vs-WebAssembly digest comparison; a mismatch blocks deployment.' },
];
const E: [string, string][] = [['clients', 'server'], ['server', 'book'], ['server', 'journal'], ['server', 'disk'], ['journal', 'disk'], ['book', 'ref'], ['itch', 'udp'], ['book', 'wasm']];
const tone = { core: '#6ab0ff', io: '#9b8cff', verify: '#2fd17f', web: '#e0b04a' } as const;
const H = 54;
const centre = (n: Node) => ({ x: n.x + n.w / 2, y: n.y + H / 2 });

export default function Architecture() {
  const [sel, setSel] = useState('book');
  const node = N.find((n) => n.id === sel)!;
  return (
    <div className="mx-auto max-w-6xl px-4 pt-8">
      <SectionTitle kicker="Architecture" title="One deterministic core, with everything else feeding or checking it" sub="Click a box. The matching core is single-threaded on purpose; concurrency appears only around journaling, where measurements justified it." />
      <div className="grid gap-5 lg:grid-cols-[1.4fr_1fr]">
        <section className="panel overflow-x-auto">
          <svg viewBox="0 0 620 330" className="min-w-[520px] w-full" role="img" aria-label="Module diagram">
            <defs><marker id="ar" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse"><path d="M 0 0 L 10 5 L 0 10 z" fill="#4a586b" /></marker></defs>
            {E.map(([a, b]) => { const A = centre(N.find((n) => n.id === a)!), B = centre(N.find((n) => n.id === b)!); const on = sel === a || sel === b; return <line key={a + b} x1={A.x} y1={A.y} x2={B.x} y2={B.y} stroke={on ? '#6ab0ff' : '#2a3441'} strokeWidth={on ? 2 : 1.2} markerEnd="url(#ar)" style={{ transition: 'stroke .2s' }} />; })}
            {N.map((n) => (
              <g key={n.id} onClick={() => setSel(n.id)} onKeyDown={(e) => (e.key === 'Enter' || e.key === ' ') && setSel(n.id)} tabIndex={0} role="button" aria-label={n.label} style={{ cursor: 'pointer' }}>
                <rect x={n.x} y={n.y} width={n.w} height={H} rx="10" fill={sel === n.id ? '#162030' : '#0e131a'} stroke={tone[n.tone]} strokeWidth={sel === n.id ? 2.5 : 1.2} style={{ transition: 'all .2s' }} />
                <text x={n.x + n.w / 2} y={n.y + H / 2 + 4} textAnchor="middle" fill="#dfe6f0" fontSize="12" fontWeight="600">{n.label}</text>
              </g>
            ))}
          </svg>
          <div className="mt-2 flex flex-wrap gap-4 text-[11px] text-dim">{(['core', 'io', 'verify', 'web'] as const).map((t) => <span key={t} className="flex items-center gap-1.5"><span className="h-2.5 w-2.5 rounded-sm" style={{ background: tone[t] }} />{{ core: 'matching core', io: 'I/O and persistence', verify: 'verification', web: 'browser build' }[t]}</span>)}</div>
        </section>
        <section className="panel" aria-live="polite">
          <h2 className="h2">{node.label}</h2>
          <p className="text-[13px] leading-relaxed">{node.what}</p>
          <div className="mt-4 text-[11px] font-semibold uppercase tracking-wider text-dim">Where</div>
          <ul className="mt-1 space-y-1">{node.files.map((f) => <li key={f} className="num text-[12px] text-accent"><a className="hover:underline" href={`https://github.com/varuni09/ApexExchange/${f.endsWith('/') ? 'tree' : 'blob'}/main/${f}`} target="_blank" rel="noreferrer">{f}</a></li>)}</ul>
          <div className="mt-4 text-[11px] font-semibold uppercase tracking-wider text-dim">How it is tested</div>
          <p className="mt-1 text-[13px] leading-relaxed text-dim">{node.tests}</p>
        </section>
      </div>
    </div>
  );
}

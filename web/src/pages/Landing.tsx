import { Link } from 'react-router-dom';
import { HeroBook } from '../components/HeroBook';
import { Callout, CountUp, Reveal } from '../components/ui';

const FACTS = ['268.7 million ITCH messages replayed with 0 parse errors', '500,000 randomized operations matched against a reference engine', '10 of 10 kill -9 rounds kept every acknowledged order', '4,000 journal damage patterns tested'];

const SKILLS = [
  ['Low-latency C++20', 'Order book, SPSC queue and allocation experiments with baselines.', '/performance'],
  ['Networking', 'Epoll TCP server, binary framing and a UDP feed with gap recovery.', '/architecture'],
  ['Durability', 'CRC journal, snapshots, recovery and failure tests.', '/reliability'],
  ['Verification', 'Differential and fuzz tests, plus native versus WebAssembly checks.', '/verify'],
] as const;

const FEATURES = [
  { to: '/terminal', title: 'Trade against the engine', body: 'Send limit and market orders, watch the book, depth and tape update, and step through a guided demonstration that checks the engine against price-time priority.' },
  { to: '/verify', title: 'Verify native vs WebAssembly', body: 'Re-run seeded scenarios of up to 500,000 operations in your own browser and compare every trade count and a hash of the whole result with the native build.' },
  { to: '/performance', title: 'Measurements, with their limits', body: 'Queue, group-commit, batch-cap and strategy experiments, drawn from committed raw files, each with what it does not show.' },
  { to: '/reliability', title: 'What can be lost', body: 'Pick a failure and see which stage of a command survives it, and which of those claims were actually tested.' },
  { to: '/architecture', title: 'How it fits together', body: 'An interactive module map: the single-threaded core, the journal pipeline, ITCH replay, the UDP feed and the browser build.' },
];

export default function Landing() {
  return (
    <div className="mx-auto max-w-7xl px-4">
      <section className="grid items-center gap-10 pb-10 pt-12 lg:grid-cols-[1fr_1.05fr] lg:pt-20">
        <div className="animate-floatIn">
          <h1 className="text-5xl font-medium leading-[1.04] sm:text-6xl lg:text-[4.5rem]">
            {['A matching engine', 'you can trade against,', 'break and verify'].map((t, i) => (
              <span key={t} className="line" style={{ animationDelay: `${i * 140}ms` }}>{t} </span>
            ))}
          </h1>
          <p className="mt-5 max-w-xl text-[16px] leading-relaxed text-dim">ApexExchange is a from-scratch C++ limit order book with a reference engine, ITCH replay, a crash-tested journal and a UDP feed. The order book on this page is that same C++ code, running in your browser. Nothing here is matched in JavaScript.</p>
          <div className="mt-8 flex flex-wrap gap-3">
            <Link to="/terminal" className="btn-primary sheen !px-5 !py-2.5 text-sm">Open the terminal</Link>
            <Link to="/verify" className="btn !px-5 !py-2.5 text-sm">Verify it yourself</Link>
            <a className="btn !px-5 !py-2.5 text-sm" href="https://github.com/varuni09/ApexExchange" target="_blank" rel="noreferrer">Read the code</a>
          </div>
        </div>
        <div className="animate-floatIn" style={{ animationDelay: '120ms' }}><HeroBook /></div>
      </section>

      <div className="ticker mb-10 border-y border-line/70 py-3 text-[13px] text-dim">
        <div>
          {[0, 1].map((copy) => (
            <ul key={copy} className="flex" aria-hidden={copy === 1}>
              {FACTS.map((t) => <li key={t} className="flex items-center gap-8 whitespace-nowrap pr-8"><span>{t}</span><span className="h-1 w-1 rounded-full bg-accent" /></li>)}
            </ul>
          ))}
        </div>
      </div>

      <Reveal>
        <section className="mb-12">
          <h2 className="mb-5 text-3xl font-medium">What I built, and where to check it</h2>
          <div className="grid gap-x-8 sm:grid-cols-2 lg:grid-cols-4">
            {SKILLS.map(([name, text, to]) => (
              <Link key={name} to={to} className="group border-t border-line py-4 transition-colors hover:border-accent">
                <h3 className="text-xl transition-colors group-hover:text-accent">{name}</h3>
                <p className="mt-2 text-[13px] leading-relaxed text-dim">{text}</p>
              </Link>
            ))}
          </div>
        </section>
      </Reveal>

      <Reveal>
        <section className="grid gap-3 sm:grid-cols-2 lg:grid-cols-4" aria-label="Verification at a glance">
          {[
            { v: 12, suffix: ' / 12', label: 'seeded scenarios identical, native vs WebAssembly (up to 500,000 operations each)' },
            { v: 160, suffix: '+', label: 'automated checks reported by the repository; see CI and sanitizer reports' },
            { v: 10, suffix: ' / 10', label: 'kill -9 rounds against the real server: every acknowledged order was in the journal' },
            { v: 4000, suffix: '', label: 'random journal damage patterns checked by a property test' },
          ].map((s) => (
            <div key={s.label} className="panel">
              <div className="text-3xl font-semibold tracking-tight"><CountUp to={s.v} />{s.suffix}</div>
              <div className="mt-1 text-[12px] leading-snug text-dim">{s.label}</div>
            </div>
          ))}
        </section>
      </Reveal>

      <section className="mt-16">
        <Reveal><h2 className="mb-6 text-2xl font-semibold tracking-tight sm:text-3xl">Explore</h2></Reveal>
        <div className="grid gap-4 md:grid-cols-2 lg:grid-cols-3">
          {FEATURES.map((f, i) => (
            <Reveal key={f.to} delay={i * 70}>
              <Link to={f.to} className="group panel block h-full transition hover:-translate-y-0.5 hover:border-accent/60">
                <div className="mb-2 flex items-center justify-between"><h3 className="text-[15px] font-semibold">{f.title}</h3><span className="text-dim transition group-hover:translate-x-1 group-hover:text-accent">→</span></div>
                <p className="text-[13px] leading-relaxed text-dim">{f.body}</p>
              </Link>
            </Reveal>
          ))}
        </div>
      </section>

      <Reveal>
        <section className="mt-16 grid gap-4 md:grid-cols-2">
          <Callout title="Honest by design" tone="info">Native performance measurements are from committed reports on one WSL2 laptop; each page states its limitations. Power-loss durability, hardware counters and native-Linux reruns are listed as not done, not implied.</Callout>
          <Callout title="Not a trading product">It is an educational simulation. It never trades real money, the data is synthetic, and the strategy sandbox says nothing about profitability in real markets.</Callout>
        </section>
      </Reveal>
    </div>
  );
}

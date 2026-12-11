import { NavLink, Link } from 'react-router-dom';
import { useEngineState } from '../engine-context';
import { CommandMenu } from './CommandMenu';

const links = [
  ['/terminal', 'Terminal'], ['/verify', 'Verify'], ['/performance', 'Performance'], ['/reliability', 'Reliability'], ['/architecture', 'Architecture'],
] as const;

export function Nav() {
  const st = useEngineState();
  const dot = st.status === 'ready' ? 'bg-buy' : st.status === 'error' ? 'bg-sell' : 'bg-warn animate-pulseDot';
  return (
    <header className="sticky top-0 z-30 border-b border-line/70 bg-bg/70 backdrop-blur-xl">
      <div className="mx-auto flex max-w-7xl flex-wrap items-center gap-x-6 gap-y-2 px-4 py-3">
        <Link to="/" className="flex items-center gap-2 text-[15px] font-semibold tracking-tight">
          <span className="grid h-7 w-7 place-items-center rounded-md bg-accent text-[13px] font-bold text-[#06101c]">A</span>
          ApexExchange
        </Link>
        <nav className="flex flex-wrap gap-1 text-[13px]" aria-label="Main">
          {links.map(([to, label]) => (
            <NavLink key={to} to={to} className={({ isActive }) => `rounded-md px-3 py-1.5 transition ${isActive ? 'bg-accent/15 text-accent' : 'text-dim hover:text-ink'}`}>{label}</NavLink>
          ))}
        </nav>
        <div className="ml-auto flex items-center gap-3 text-xs text-dim">
          <span className="flex items-center gap-1.5" title="State of the C++ engine compiled to WebAssembly"><span className={`h-2 w-2 rounded-full ${dot}`} />engine {st.status}</span>
          <CommandMenu />
          <a className="rounded-md border border-line px-2.5 py-1 hover:border-accent hover:text-ink" href="https://github.com/varuni09/ApexExchange" target="_blank" rel="noreferrer">GitHub</a>
        </div>
      </div>
      <div className="progress" aria-hidden="true" />
    </header>
  );
}

export function Footer() {
  return (
    <footer className="mt-20 border-t border-line/70 py-8 text-xs text-dim">
      <div className="mx-auto max-w-7xl px-4 leading-relaxed">
        ApexExchange · Built by Varuni Lukesh Dekate. An educational simulation. It never trades real money. All market data on this site is synthetic. Numbers on the Performance and Reliability pages come from
        committed raw files in the repository, measured on one laptop under WSL2, and each page states what they do not show.
      </div>
    </footer>
  );
}

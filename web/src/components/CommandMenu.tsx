import { useEffect, useRef, useState } from 'react';
import { useNavigate } from 'react-router-dom';

const PAGES = [['/', 'Home'], ['/terminal', 'Terminal'], ['/verify', 'Verify'], ['/performance', 'Performance'], ['/reliability', 'Reliability'], ['/architecture', 'Architecture']] as const;

/** Ctrl/⌘+K jump menu. A native <dialog> provides the focus trap and Escape handling. */
export function CommandMenu() {
  const ref = useRef<HTMLDialogElement>(null);
  const [q, setQ] = useState('');
  const go = useNavigate();
  const open = () => { setQ(''); if (!ref.current?.open) ref.current?.showModal(); };
  useEffect(() => {
    const key = (e: KeyboardEvent) => {
      if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'k') { e.preventDefault(); open(); }
    };
    window.addEventListener('keydown', key);
    return () => window.removeEventListener('keydown', key);
  }, []);
  const hits = PAGES.filter(([, name]) => name.toLowerCase().includes(q.trim().toLowerCase()));
  const pick = (to: string) => { ref.current?.close(); go(to); };
  return (
    <>
      <button className="btn !px-2.5 !py-1 text-xs" onClick={open} aria-label="Open jump menu">Jump <kbd className="num text-dim">Ctrl/⌘ K</kbd></button>
      <dialog ref={ref} className="panel mt-24 w-[min(92vw,26rem)] !p-2 text-ink backdrop:bg-black/60 backdrop:backdrop-blur-sm">
        <input className="input" autoFocus placeholder="Go to page" aria-label="Go to page" value={q}
          onChange={(e) => setQ(e.target.value)}
          onKeyDown={(e) => { if (e.key === 'Enter' && hits[0]) pick(hits[0][0]); }} />
        <ul className="mt-2">
          {hits.map(([to, name]) => (
            <li key={to}><button className="w-full rounded-lg px-3 py-2 text-left hover:bg-white/10" onClick={() => pick(to)}>{name}</button></li>
          ))}
        </ul>
      </dialog>
    </>
  );
}

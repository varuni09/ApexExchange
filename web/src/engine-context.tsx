import { createContext, useContext, useEffect, useState, type ReactNode } from 'react';
import { loadEngine, type Engine, type EngineSession } from './lib/engine';

type State = { status: 'loading' } | { status: 'ready'; engine: Engine } | { status: 'error'; message: string };
const Ctx = createContext<State>({ status: 'loading' });
let cached: Promise<Engine> | null = null;

export function EngineProvider({ children }: { children: ReactNode }) {
  const [state, setState] = useState<State>({ status: 'loading' });
  useEffect(() => {
    let alive = true;
    cached ??= loadEngine();
    cached.then(
      (engine) => alive && setState({ status: 'ready', engine }),
      (e: unknown) => { cached = null; if (alive) setState({ status: 'error', message: e instanceof Error ? e.message : String(e) }); },
    );
    return () => { alive = false; };
  }, []);
  return <Ctx.Provider value={state}>{children}</Ctx.Provider>;
}

export const useEngineState = () => useContext(Ctx);

/** One engine session for the lifetime of the calling component. Returns null until the engine has loaded. */
export function useSession(): EngineSession | null {
  const st = useEngineState();
  const [session, setSession] = useState<EngineSession | null>(null);
  useEffect(() => {
    if (st.status !== 'ready') return;
    const s = st.engine.newSession();
    setSession(s);
    return () => { s.destroy(); setSession(null); };
  }, [st]);
  return session;
}

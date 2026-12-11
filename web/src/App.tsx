import { Suspense, lazy, useEffect } from 'react';
import { HashRouter, Route, Routes, useLocation } from 'react-router-dom';
import { Footer, Nav } from './components/Nav';
import { EngineProvider } from './engine-context';
import Landing from './pages/Landing';

const Terminal = lazy(() => import('./pages/Terminal'));
const Verify = lazy(() => import('./pages/Verify'));
const Performance = lazy(() => import('./pages/Performance'));
const Reliability = lazy(() => import('./pages/Reliability'));
const Architecture = lazy(() => import('./pages/Architecture'));

function ScrollTop() {
  const { pathname } = useLocation();
  useEffect(() => { window.scrollTo(0, 0); }, [pathname]);
  return null;
}

export default function App() {
  return (
    <HashRouter>
      <EngineProvider>
        <ScrollTop />
        <Nav />
        <main>
          <Suspense fallback={<div className="mx-auto max-w-7xl px-4 pt-10 text-dim">Loading…</div>}>
            <Routes>
              <Route path="/" element={<Landing />} />
              <Route path="/terminal" element={<Terminal />} />
              <Route path="/verify" element={<Verify />} />
              <Route path="/performance" element={<Performance />} />
              <Route path="/reliability" element={<Reliability />} />
              <Route path="/architecture" element={<Architecture />} />
              <Route path="*" element={<div className="mx-auto max-w-7xl px-4 pt-10">Page not found.</div>} />
            </Routes>
          </Suspense>
        </main>
        <Footer />
      </EngineProvider>
    </HashRouter>
  );
}

// Typed view of the JSON the C++ engine returns (wasm/apex_wasm.cpp). No matching logic lives in the web app.
export interface Trade { seq: number; buy: number; sell: number; price: number; qty: number; aggressor: 'Buy' | 'Sell' }
export interface SubmitOk { id: number; status: string; filled: number; resting: number; cancelled: number; trades: Trade[] }
export interface Failure { error: string }
export interface CancelOk { id: number; cancelled: boolean }
export interface Level { price: number; qty: number; orders: number }
export interface RestingOrder { id: number; side: 'Buy' | 'Sell'; price: number; qty: number }
export interface Snapshot {
  bids: Level[]; asks: Level[]; best_bid: number | null; best_ask: number | null; spread: number | null;
  order_count: number; invariants_ok: boolean; trade_count: number; filled_total: number; orders_submitted: number; orders: RestingOrder[];
}
export interface TradesPage { trades: Trade[]; last_seq: number; history_limit: number }
export interface Scenario { seed: number; ops: number; trades: number; filled: number; resting: number; invariants_ok: boolean; digest: string }
export interface Info { abi: number; limits: Record<string, number> }

export const isFailure = (r: unknown): r is Failure => typeof r === 'object' && r !== null && 'error' in r;

export interface EngineSession {
  reset(): unknown;
  submit(side: number, type: number, priceTicks: number, qty: number): SubmitOk | Failure;
  cancel(id: number): CancelOk | Failure;
  snapshot(): Snapshot;
  trades(afterSeq?: number): TradesPage;
  seedMarket(seed: number, ops: number): { ok: true; resting: number } | Failure;
  destroy(): void;
}
export interface Engine {
  newSession(): EngineSession;
  runScenarioRaw(seed: number, ops: number): string;
  info(): Info;
  memoryBytes(): number;
}

/** Loads the Emscripten module and the thin JS wrapper from /engine/ (copied there by scripts/sync-engine.mjs). */
export async function loadEngine(): Promise<Engine> {
  const base = import.meta.env.BASE_URL;
  const [wrapper, factory] = await Promise.all([
    import(/* @vite-ignore */ `${base}engine/engine.mjs`),
    import(/* @vite-ignore */ `${base}engine/apex_engine.mjs`),
  ]);
  return (await wrapper.createEngine(factory.default)) as Engine;
}

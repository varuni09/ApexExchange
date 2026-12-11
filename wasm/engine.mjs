// Thin JavaScript wrapper over the C interface in apex_wasm.cpp. It contains no matching logic.
export async function createEngine(factory) {
  const M = await factory();
  const w = (name, ret, args) => M.cwrap(name, ret, args);
  const api = {
    create: w('apex_create', 'number', []),
    destroy: w('apex_destroy', null, ['number']),
    count: w('apex_session_count', 'number', []),
    reset: w('apex_reset', 'string', ['number']),
    submit: w('apex_submit', 'string', ['number', 'number', 'number', 'number', 'number']),
    cancel: w('apex_cancel', 'string', ['number', 'number']),
    snapshot: w('apex_snapshot', 'string', ['number']),
    trades: w('apex_trades', 'string', ['number', 'number']),
    seed: w('apex_seed_market', 'string', ['number', 'number', 'number']),
    scenario: w('apex_run_scenario', 'string', ['number', 'number']),
    info: w('apex_info', 'string', []),
  };
  class Session {
    constructor() {
      this.h = api.create();
      if (!this.h) throw new Error('could not create engine session (out of memory)');
    }
    #ok() { if (!this.h) throw new Error('session already destroyed'); return this.h; }
    reset() { return JSON.parse(api.reset(this.#ok())); }
    // side: 0 buy, 1 sell. type: 0 limit, 1 market. price in ticks (1 tick = $0.0001). qty in shares.
    submit(side, type, priceTicks, qty) { return JSON.parse(api.submit(this.#ok(), side, type, priceTicks, qty)); }
    cancel(id) { return JSON.parse(api.cancel(this.#ok(), id)); }
    snapshot() { return JSON.parse(api.snapshot(this.#ok())); }
    trades(afterSeq = 0) { return JSON.parse(api.trades(this.#ok(), afterSeq)); }
    seedMarket(seed, ops) { return JSON.parse(api.seed(this.#ok(), seed, ops)); }
    destroy() { if (this.h) { api.destroy(this.h); this.h = 0; } }
  }
  return {
    newSession: () => new Session(),
    runScenarioRaw: (seed, ops) => api.scenario(seed, ops),
    info: () => JSON.parse(api.info()),
    sessionCount: () => api.count(),
    memoryBytes: () => M.HEAPU8.length,
  };
}

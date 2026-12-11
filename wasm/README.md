# WebAssembly build of the order book (Phase 10, milestone 1)

The C++ `OrderBook` compiled to WebAssembly with a small C interface (`apex_wasm.cpp`). No matching logic is
written in JavaScript. Only `src/core/order.cpp` and `src/orderbook/order_book.cpp` are compiled for the browser;
networking and persistence code is not touched.

| File | Purpose |
|---|---|
| `apex_wasm.cpp` | C interface: sessions, limits, deterministic synthetic flow, JSON output |
| `engine.mjs` | Thin JS wrapper over that interface (no engine logic) |
| `demo.html` | Milestone 1 page: order entry, book, trades, raw engine response, guided demonstration |
| `test_api.cpp` | Native tests of the C interface (`ctest -R WasmApi`) |
| `scenario_native.cpp`, `verify.mjs`, `compare.sh` | Native vs WebAssembly comparison on seeded scenarios |
| `build.sh` | Emscripten build of the isolated target |

Limits enforced in C++: 5,000 resting orders per session, quantity 1 to 1,000,000, price 1 to 1,000,000,000 ticks
($0.0001 to $100,000), last 10,000 trades kept. Ids, prices and sequence numbers cross the boundary as JavaScript
numbers and are range-checked to 2^53 - 1, so nothing is rounded silently.

Handles: sessions are addressed by small integers from a registry (at most 64 live; ids are never reused), so a stale or
forged handle returns `{"error":"invalid session handle"}` instead of touching freed memory. `side` and `type` cross the
boundary as doubles and are validated there, because an `int` parameter would silently turn 0.5 or NaN into 0.

Tests: `ctest -R WasmApi` (native, 86 checks; also run under ASan/UBSan), `node wasm/verify.mjs` (19 checks against the
compiled module), `node wasm/stress.mjs` (19 checks: leaks, memory plateau, limits, hostile input, stale handles) and
`wasm/compare.sh` (12 seeded scenarios, up to 500,000 operations each, native digest must equal WebAssembly digest).

Status: the checks above pass with the module built by wasi-sdk 25 (the same C++ sources, exceptions disabled). The
Emscripten build that the website ships is built and checked by the Pages workflow; this repository does not record that
result here, so look at the latest Pages run.

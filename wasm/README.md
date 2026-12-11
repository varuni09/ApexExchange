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

Status: the C interface is tested natively (plain, ASan/UBSan). The Emscripten build is not yet verified;
the result of `wasm/compare.sh` is what proves native and WebAssembly agree.

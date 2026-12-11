#!/usr/bin/env bash
# Native vs WebAssembly: both run the same seeded scenarios through the same C++ code; digests must be identical.
# Run from the repo root after building both (cmake build in ./build, and wasm/build.sh).
set -u
cd "$(dirname "$0")/.."
NATIVE=${NATIVE:-build/apex_wasm_scenario}
[ -x "$NATIVE" ] || { echo "missing $NATIVE: build it with cmake first"; exit 1; }
[ -f wasm/dist/apex_engine.mjs ] || { echo "missing wasm/dist/apex_engine.mjs: run wasm/build.sh first"; exit 1; }
"$NATIVE" > wasm/dist/native_digests.txt
node wasm/verify.mjs --digests > wasm/dist/wasm_digests.txt || exit 1
if diff -q wasm/dist/native_digests.txt wasm/dist/wasm_digests.txt > /dev/null; then
  echo "IDENTICAL: $(wc -l < wasm/dist/native_digests.txt) scenarios, native and WebAssembly agree on every trade count, fill total, resting count and digest"
else
  echo "MISMATCH:"; diff wasm/dist/native_digests.txt wasm/dist/wasm_digests.txt | head -20; exit 1
fi

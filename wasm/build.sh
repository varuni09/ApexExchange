#!/usr/bin/env bash
# Builds the isolated WebAssembly module from ONLY the portable engine sources (no networking, no persistence).
# Needs Emscripten on PATH (see wasm/README.md). Run from the repo root: wasm/build.sh
set -euo pipefail
cd "$(dirname "$0")/.."
command -v em++ > /dev/null || { echo "em++ not found: activate emsdk first (source ~/emsdk/emsdk_env.sh)"; exit 1; }
mkdir -p wasm/dist
EXPORTS=_apex_create,_apex_destroy,_apex_session_count,_apex_reset,_apex_submit,_apex_cancel,_apex_snapshot,_apex_trades,_apex_seed_market,_apex_run_scenario,_apex_info,_malloc,_free
em++ -std=c++20 -O2 -Iinclude \
  wasm/apex_wasm.cpp src/core/order.cpp src/orderbook/order_book.cpp \
  -o wasm/dist/apex_engine.mjs \
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createApexEngine \
  -sEXPORTED_FUNCTIONS=$EXPORTS -sEXPORTED_RUNTIME_METHODS=cwrap,HEAPU8 \
  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=33554432 -sMAXIMUM_MEMORY=268435456 \
  -sENVIRONMENT=web,worker,node -sFILESYSTEM=0 -sASSERTIONS=1
ls -l wasm/dist

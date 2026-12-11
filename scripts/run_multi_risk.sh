#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-multi-risk.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; SAN_OPS=${SAN_OPS:-10000}; SEEDS=${SEEDS:-"42 123 2027"}; WORKERS=${WORKERS:-"1 2 4"}; EPOCHS=${EPOCHS:-"16 64 256"}; TSAN=${TSAN:-0}
allowed=(); for w in $WORKERS; do [[ $w =~ ^[1-8]$ ]] || exit 2; if ((w<= $(nproc))); then allowed+=("$w"); else echo "Skipping $w workers: insufficient logical CPUs"; fi; done
[[ ${#allowed[@]} -gt 0 ]] || exit 2
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; lscpu; echo "OPS=$OPS SAN_OPS=$SAN_OPS SEEDS=$SEEDS WORKERS=${allowed[*]} EPOCHS=$EPOCHS TSAN=$TSAN"; } > "$OUT/environment.txt"
cmake -S apps/multi_risk_lab -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release 2>&1 | tee "$OUT/release-configure.log"
cmake --build "$BUILD/release" -j2 2>&1 | tee "$OUT/release-build.log"
BIN="$BUILD/release/apex_multi_risk"
timeout 60 "$BIN" selftest | tee "$OUT/directed.log"
HEADER='mode,seed,workers,epoch,attempted,epochs,admitted,invalid,unknown,position,gross,open,turnover,capacity,cancels,trades,elapsed_ns,verification'
echo "$HEADER" > "$OUT/runs.csv"
for mode in pressure roundtrip; do for seed in $SEEDS; do for epoch in $EPOCHS; do for w in "${allowed[@]}"; do
  timeout 180 "$BIN" "$OPS" "$seed" "$w" "$epoch" "$mode" | tee -a "$OUT/runs.csv"
done; done; done; done
cmake -S apps/multi_risk_lab -B "$BUILD/san" -DCMAKE_BUILD_TYPE=Debug -DAPEX_RISK_SANITIZE=ON 2>&1 | tee "$OUT/sanitized-configure.log"
cmake --build "$BUILD/san" -j2 2>&1 | tee "$OUT/sanitized-build.log"
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
{ timeout 60 "$BUILD/san/apex_multi_risk" selftest; for mode in pressure roundtrip; do timeout 180 "$BUILD/san/apex_multi_risk" "$SAN_OPS" 42 2 64 "$mode"; done; } 2>&1 | tee "$OUT/sanitized-test.log"
if [[ $TSAN == 1 ]]; then
  cmake -S apps/multi_risk_lab -B "$BUILD/tsan" -DCMAKE_BUILD_TYPE=Debug -DAPEX_RISK_TSAN=ON 2>&1 | tee "$OUT/tsan-configure.log"
  cmake --build "$BUILD/tsan" -j2 2>&1 | tee "$OUT/tsan-build.log"
  export TSAN_OPTIONS=halt_on_error=1
  { timeout 60 "$BUILD/tsan/apex_multi_risk" selftest; for mode in pressure roundtrip; do timeout 180 "$BUILD/tsan/apex_multi_risk" "$SAN_OPS" 42 2 64 "$mode"; done; } 2>&1 | tee "$OUT/tsan-test.log"
fi
python3 scripts/summarize_multi_risk.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

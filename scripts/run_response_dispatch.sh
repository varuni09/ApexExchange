#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-dispatch.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; SAN_OPS=${SAN_OPS:-10000}; SEEDS=${SEEDS:-"42 123 2027"}; REPS=${REPS:-2}; WORKERS=${WORKERS:-"1 2 4 6"}; CAPS=${CAPS:-"64 4096"}; RATES=${RATES:-"1000000 4000000 8000000"}; PIN=${PIN:-pin}; TSAN=${TSAN:-0}; MAILBOX=${MAILBOX:-8}
CPUS=$(nproc); allowed=()
for w in $WORKERS; do
  [[ $w =~ ^[1-9][0-9]*$ ]] || exit 2
  if ((w+2<=CPUS && w<=16)); then allowed+=("$w"); else echo "Skipping $w workers: reserve CPUs for ingress and dispatcher"; fi
done
[[ ${#allowed[@]} -gt 0 ]] || { echo 'Need at least three logical CPUs' >&2; exit 2; }
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; lscpu; taskset -pc $$; echo "OPS=$OPS SAN_OPS=$SAN_OPS SEEDS=$SEEDS REPS=$REPS WORKERS=${allowed[*]} CAPS=$CAPS RATES=$RATES PIN=$PIN TSAN=$TSAN MAILBOX=$MAILBOX"; } > "$OUT/environment.txt"
cmake -S apps/response_dispatch_lab -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release 2>&1 | tee "$OUT/release-configure.log"
cmake --build "$BUILD/release" -j2 2>&1 | tee "$OUT/release-build.log"
BIN="$BUILD/release/apex_response_dispatch"
for i in {1..5}; do timeout 60 "$BIN" selftest; done | tee "$OUT/directed.log"
echo 'rep,mode,seed,workers,ingress_cap,completion_cap,mailbox_cap,rate,attempted,affinity,admitted,queue_reject,closed_reject,delivered,undeliverable,disconnected,completion_full,elapsed_ns,completed_per_s,delivered_p99_ns,dispatch_p99_ns,verification' > "$OUT/runs.csv"
for seed in $SEEDS; do for cap in $CAPS; do for rate in $RATES; do for ((rep=1;rep<=REPS;rep++)); do for w in "${allowed[@]}"; do
  modes=(healthy stalled); if ((rep%2==0)); then modes=(stalled healthy); fi
  for mode in "${modes[@]}"; do
    line=$(timeout 120 "$BIN" "$OPS" "$seed" "$w" "$cap" "$cap" "$MAILBOX" "$rate" "$mode" "$PIN")
    printf '%s,%s\n' "$rep" "$line" | tee -a "$OUT/runs.csv"
  done
done; done; done; done; done
cmake -S apps/response_dispatch_lab -B "$BUILD/san" -DCMAKE_BUILD_TYPE=Debug -DAPEX_DISPATCH_SANITIZE=ON 2>&1 | tee "$OUT/sanitized-configure.log"
cmake --build "$BUILD/san" -j2 2>&1 | tee "$OUT/sanitized-build.log"
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
{ timeout 60 "$BUILD/san/apex_response_dispatch" selftest; for mode in healthy stalled; do timeout 120 "$BUILD/san/apex_response_dispatch" "$SAN_OPS" 42 2 64 64 "$MAILBOX" 1000000 "$mode" unpin; done; } 2>&1 | tee "$OUT/sanitized-test.log"
if [[ $TSAN == 1 ]]; then
  cmake -S apps/response_dispatch_lab -B "$BUILD/tsan" -DCMAKE_BUILD_TYPE=Debug -DAPEX_DISPATCH_TSAN=ON 2>&1 | tee "$OUT/tsan-configure.log"
  cmake --build "$BUILD/tsan" -j2 2>&1 | tee "$OUT/tsan-build.log"
  export TSAN_OPTIONS=halt_on_error=1
  { timeout 60 "$BUILD/tsan/apex_response_dispatch" selftest; for mode in healthy stalled; do timeout 120 "$BUILD/tsan/apex_response_dispatch" "$SAN_OPS" 42 2 64 64 "$MAILBOX" 1000000 "$mode" unpin; done; } 2>&1 | tee "$OUT/tsan-test.log"
fi
python3 scripts/summarize_response_dispatch.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

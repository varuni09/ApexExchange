#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-live-shard.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; SAN_OPS=${SAN_OPS:-10000}; SEEDS=${SEEDS:-"42 123 2027"}; REPS=${REPS:-2}; SYMBOLS=${SYMBOLS:-16}; WORKERS=${WORKERS:-"1 2 3 4 7 8"}; CAPS=${CAPS:-"64 4096"}; RATES=${RATES:-"1000000 4000000 8000000"}; PIN=${PIN:-pin}; TSAN=${TSAN:-0}
CPUS=$(nproc); allowed=()
for w in $WORKERS; do
  [[ $w =~ ^[1-9][0-9]*$ ]] || { echo "Invalid worker count: $w" >&2; exit 2; }
  if (( w+1 <= CPUS && w <= SYMBOLS )); then allowed+=("$w"); else echo "Skipping $w workers (one CPU reserved for ingress; available=$CPUS)"; fi
done
[[ " ${allowed[*]} " == *" 1 "* ]] || { echo 'Include worker count 1; at least two logical CPUs required' >&2; exit 2; }
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; lscpu; taskset -pc $$; echo "OPS=$OPS SAN_OPS=$SAN_OPS SEEDS=$SEEDS REPS=$REPS SYMBOLS=$SYMBOLS WORKERS=${allowed[*]} CAPS=$CAPS RATES=$RATES PIN=$PIN TSAN=$TSAN NPROC=$CPUS"; } > "$OUT/environment.txt"
cmake -S apps/live_shard_lab -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release 2>&1 | tee "$OUT/release-configure.log"
cmake --build "$BUILD/release" -j2 2>&1 | tee "$OUT/release-build.log"
BIN="$BUILD/release/apex_live_shard"
timeout 60 "$BIN" selftest | tee "$OUT/directed.log"
echo 'rep,pattern,seed,symbols,workers,capacity,offered_rate,attempted,affinity,admitted,rejected,producer_ns,elapsed_ns,completed_per_s,response_p50_ns,response_p99_ns,response_p999_ns,response_p9999_ns,queue_p99_ns,service_p99_ns,ingress_lag_p99_ns,peak_queue_estimate,max_worker_commands,trades,verification' > "$OUT/runs.csv"
for pattern in balanced hot; do for seed in $SEEDS; do for cap in $CAPS; do for rate in $RATES; do for ((rep=1;rep<=REPS;rep++)); do
  run=("${allowed[@]}"); if ((rep%2==0)); then mapfile -t run < <(printf '%s\n' "${allowed[@]}" | tac); fi
  for w in "${run[@]}"; do
    line=$(timeout 120 "$BIN" "$OPS" "$seed" "$SYMBOLS" "$w" "$cap" "$rate" "$pattern" "$PIN")
    printf '%s,%s\n' "$rep" "$line" | tee -a "$OUT/runs.csv"
  done
done; done; done; done; done
cmake -S apps/live_shard_lab -B "$BUILD/san" -DCMAKE_BUILD_TYPE=Debug -DAPEX_LIVE_SANITIZE=ON 2>&1 | tee "$OUT/sanitized-configure.log"
cmake --build "$BUILD/san" -j2 2>&1 | tee "$OUT/sanitized-build.log"
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
SANW=1; if ((CPUS>=3)); then SANW=2; fi
{ timeout 60 "$BUILD/san/apex_live_shard" selftest; for pattern in balanced hot; do timeout 120 "$BUILD/san/apex_live_shard" "$SAN_OPS" 42 "$SYMBOLS" "$SANW" 64 1000000 "$pattern" unpin; done; } 2>&1 | tee "$OUT/sanitized-test.log"
if [[ $TSAN == 1 ]]; then
  cmake -S apps/live_shard_lab -B "$BUILD/tsan" -DCMAKE_BUILD_TYPE=Debug -DAPEX_LIVE_TSAN=ON 2>&1 | tee "$OUT/tsan-configure.log"
  cmake --build "$BUILD/tsan" -j2 2>&1 | tee "$OUT/tsan-build.log"
  export TSAN_OPTIONS=halt_on_error=1
  { timeout 60 "$BUILD/tsan/apex_live_shard" selftest; for pattern in balanced hot; do timeout 120 "$BUILD/tsan/apex_live_shard" "$SAN_OPS" 42 "$SYMBOLS" "$SANW" 64 1000000 "$pattern" unpin; done; } 2>&1 | tee "$OUT/tsan-test.log"
fi
python3 scripts/summarize_live_shard.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

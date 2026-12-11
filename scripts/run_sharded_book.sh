#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-sharded.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-200000}; SAN_OPS=${SAN_OPS:-20000}; SEEDS=${SEEDS:-"42 123 2027"}; REPS=${REPS:-3}; SYMBOLS=${SYMBOLS:-16}; WORKERS=${WORKERS:-"1 2 4 8"}; PIN=${PIN:-pin}; TSAN=${TSAN:-0}
CPUS=$(nproc); allowed=()
for w in $WORKERS; do
  [[ $w =~ ^[1-9][0-9]*$ ]] || { echo "Invalid worker count: $w" >&2; exit 2; }
  if (( w <= CPUS && w <= SYMBOLS )); then allowed+=("$w"); else echo "Skipping $w workers (available CPUs=$CPUS, symbols=$SYMBOLS)"; fi
done
[[ " ${allowed[*]} " == *" 1 "* ]] || { echo 'Include worker count 1' >&2; exit 2; }
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; lscpu; taskset -pc $$; echo "OPS=$OPS SAN_OPS=$SAN_OPS SEEDS=$SEEDS REPS=$REPS SYMBOLS=$SYMBOLS WORKERS=${allowed[*]} PIN=$PIN TSAN=$TSAN NPROC=$CPUS"; } > "$OUT/environment.txt"
cmake -S apps/sharded_book_lab -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release 2>&1 | tee "$OUT/release-configure.log"
cmake --build "$BUILD/release" -j2 2>&1 | tee "$OUT/release-build.log"
BIN="$BUILD/release/apex_sharded_book"
"$BIN" selftest | tee "$OUT/directed.log"
echo 'rep,pattern,seed,symbols,workers,commands,affinity,elapsed_ns,commands_per_s,trades,filled,resting,max_worker_commands,verification' > "$OUT/runs.csv"
for pattern in balanced hot; do
  for seed in $SEEDS; do
    for ((rep=1; rep<=REPS; rep++)); do
      # Reverse run order on even repetitions to reduce fixed order bias.
      run=("${allowed[@]}"); if ((rep%2==0)); then mapfile -t run < <(printf '%s\n' "${allowed[@]}" | tac); fi
      for w in "${run[@]}"; do
        line=$("$BIN" "$OPS" "$seed" "$SYMBOLS" "$w" "$pattern" "$PIN")
        printf '%s,%s\n' "$rep" "$line" | tee -a "$OUT/runs.csv"
      done
    done
  done
done
cmake -S apps/sharded_book_lab -B "$BUILD/san" -DCMAKE_BUILD_TYPE=Debug -DAPEX_SHARD_SANITIZE=ON 2>&1 | tee "$OUT/sanitized-configure.log"
cmake --build "$BUILD/san" -j2 2>&1 | tee "$OUT/sanitized-build.log"
export ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
SANW=1; if ((CPUS>=2)); then SANW=2; fi
{ "$BUILD/san/apex_sharded_book" selftest; for pattern in balanced hot; do "$BUILD/san/apex_sharded_book" "$SAN_OPS" 42 "$SYMBOLS" "$SANW" "$pattern" unpin; done; } 2>&1 | tee "$OUT/sanitized-test.log"
if [[ $TSAN == 1 ]]; then
  cmake -S apps/sharded_book_lab -B "$BUILD/tsan" -DCMAKE_BUILD_TYPE=Debug -DAPEX_SHARD_TSAN=ON 2>&1 | tee "$OUT/tsan-configure.log"
  cmake --build "$BUILD/tsan" -j2 2>&1 | tee "$OUT/tsan-build.log"
  export TSAN_OPTIONS=halt_on_error=1
  { "$BUILD/tsan/apex_sharded_book" selftest; for pattern in balanced hot; do "$BUILD/tsan/apex_sharded_book" "$SAN_OPS" 42 "$SYMBOLS" "$SANW" "$pattern" unpin; done; } 2>&1 | tee "$OUT/tsan-test.log"
fi
python3 scripts/summarize_sharded_book.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

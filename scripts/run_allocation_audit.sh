#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-allocation.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; SEEDS=${SEEDS:-42 123 2027}; WIDTHS=${WIDTHS:-4096 65536}; PATTERNS=${PATTERNS:-narrow wide deep}
CPU=${CPU:-$(python3 -c 'import os; print(min(os.sched_getaffinity(0)))')}
{ date -u; git rev-parse HEAD; git status --short; uname -a; lscpu; c++ --version; echo "cpu=$CPU ops=$OPS seeds=$SEEDS widths=$WIDTHS patterns=$PATTERNS"; } > "$OUT/environment.txt"
cmake -S apps/allocation_audit -B "$BUILD" -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1 || { cat "$OUT/configure.log"; exit 1; }
cmake --build "$BUILD" -j 2 > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; exit 1; }
run=(taskset -c "$CPU" "$BUILD/apex_allocation_audit")
"${run[@]}" selftest | tee "$OUT/directed.log"
echo 'mode,pattern,seed,width,operations,preinitialized,new_calls,new_bytes,delete_calls,minor_faults,major_faults,peak_rss_kib,trades,filled,accepted,cancels,resting' > "$OUT/runs.csv"
for pattern in $PATTERNS; do
 for width in $WIDTHS; do
  for seed in $SEEDS; do
   for init in 0 1; do
    for mode in map final scan bitmap; do
     row=$("${run[@]}" "$mode" "$OPS" "$seed" "$pattern" "$width" "$init")
     echo "$row" >> "$OUT/runs.csv"
    done
   done
  done
 done
done
python3 scripts/summarize_allocation_audit.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

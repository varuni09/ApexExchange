#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=${1:-$(mktemp -d /tmp/apex-open-loop.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
OPS=${OPS:-200000}; REPS=${REPS:-3}; SEEDS=${SEEDS:-42 123 2027}; RATES=${RATES:-500000 1000000 2000000 4000000 6000000 8000000 10000000}
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
mkdir -p "$OUT/histograms"
{ date -u; git rev-parse HEAD; git status --short; uname -a; lscpu; c++ --version; } > "$OUT/environment.txt"
cmake -S apps/open_loop_bench -B "$BUILD" -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1 || { cat "$OUT/configure.log"; exit 1; }
cmake --build "$BUILD" -j 2 > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; exit 1; }
runner=()
if command -v taskset >/dev/null; then
  cpu=$(awk '/Cpus_allowed_list/{print $2}' /proc/self/status | cut -d, -f1 | cut -d- -f1)
  if taskset -c "$cpu" true; then runner=(taskset -c "$cpu"); fi
fi
printf 'affinity=%s\nops=%s reps=%s seeds=%s rates=%s\n' "${runner[*]:-not pinned}" "$OPS" "$REPS" "$SEEDS" "$RATES" >> "$OUT/environment.txt"
header=mode,pattern,seed,offered_per_sec,operations,elapsed_ns,completed_per_sec,trades,stall_ns
for m in service waiting response; do for p in p50 p95 p99 p999 p9999 max; do header+=,${m}_${p}_ns; done; done
printf '%s\n' "$header" > "$OUT/smoke.csv"
"${runner[@]}" "$BUILD/apex_open_loop" 5000 1000000 42 final steady "$OUT/smoke-histogram.csv" 2000000 >> "$OUT/smoke.csv"
python3 - "$OUT/smoke.csv" "$OUT/smoke-histogram.csv" <<'PY'
import csv, sys
r = next(csv.DictReader(open(sys.argv[1])))
assert int(r['response_max_ns']) >= 2_000_000, r
assert int(r['waiting_max_ns']) >= 2_000_000, r
from collections import Counter
c=Counter()
for row in csv.DictReader(open(sys.argv[2])): c[row['metric']] += int(row['count'])
assert c == {'service':5000,'waiting':5000,'response':5000},c
print('Fixed-arrival stall smoke test passed')
PY
printf 'rep,%s\n' "$header" > "$OUT/runs.csv"
for pattern in steady burst; do
 for seed in $SEEDS; do
  for rate in $RATES; do
   for ((rep=1;rep<=REPS;rep++)); do
    if (( rep % 2 )); then modes=(baseline final); else modes=(final baseline); fi
    for mode in "${modes[@]}"; do
     name="$pattern-$seed-$rate-$rep-$mode"
     result=$("${runner[@]}" "$BUILD/apex_open_loop" "$OPS" "$rate" "$seed" "$mode" "$pattern" "$OUT/histograms/$name.csv")
     printf '%s,%s\n' "$rep" "$result" >> "$OUT/runs.csv"
    done
   done
   echo "completed $pattern seed=$seed rate=$rate"
  done
 done
done
python3 scripts/summarize_open_loop.py "$OUT"
echo "Evidence: $OUT"

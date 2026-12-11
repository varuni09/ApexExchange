#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-cache-book.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; REPS=${REPS:-3}; SEEDS=${SEEDS:-42 123 2027}; WIDTHS=${WIDTHS:-4096 65536}; PATTERNS=${PATTERNS:-narrow wide deep}
CPU=${CPU:-$(python3 -c 'import os; print(min(os.sched_getaffinity(0)))')}
{ date -u; git rev-parse HEAD; git status --short; uname -a; lscpu; c++ --version; echo "cpu=$CPU ops=$OPS reps=$REPS seeds=$SEEDS widths=$WIDTHS patterns=$PATTERNS"; } > "$OUT/environment.txt"
cmake -S apps/cache_book_bench -B "$BUILD" -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1 || { cat "$OUT/configure.log"; exit 1; }
cmake --build "$BUILD" -j 2 > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; exit 1; }
run=(taskset -c "$CPU" "$BUILD/apex_cache_book")
"${run[@]}" selftest | tee "$OUT/verification.log"
header=mode,pattern,seed,width,operations,elapsed_ns,completed_per_sec,trades,filled,accepted,cancels,resting,estimated_book_bytes,peak_rss_kib,p50_ns,p95_ns,p99_ns,p999_ns,p9999_ns,max_ns
printf 'rep,%s\n' "$header" > "$OUT/runs.csv"
for pattern in $PATTERNS; do
 for width in $WIDTHS; do
  for seed in $SEEDS; do
   printf '%s width=%s seed=%s: ' "$pattern" "$width" "$seed" | tee -a "$OUT/verification.log"
   "${run[@]}" verify "$OPS" "$seed" "$pattern" "$width" | tee -a "$OUT/verification.log"
   for ((rep=1;rep<=REPS;rep++)); do
    modes=(map final scan bitmap)
    # rotate run order to mitigate systematic ordering bias
    for ((j=0;j<4;j++)); do
     mode=${modes[$(((rep-1+j)%4))]}
     row=$("${run[@]}" "$mode" "$OPS" "$seed" "$pattern" "$width")
     printf '%s,%s\n' "$rep" "$row" >> "$OUT/runs.csv"
    done
   done
  done
 done
done
python3 scripts/summarize_cache_book.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

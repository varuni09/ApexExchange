#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-queue-load.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
if [[ -n $(ls -A "$OUT") ]]; then echo 'Output directory must be empty' >&2; exit 2; fi
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-200000}; REPS=${REPS:-3}; SEEDS=${SEEDS:-42 123 2027}; RATES=${RATES:-500000 1000000 2000000 4000000 6000000 8000000}; CAPS=${CAPS:-64 4096}; PATTERNS=${PATTERNS:-steady burst}
# Prefer distinct physical cores if topology is exposed; otherwise explicitly record selection.
read -r producer consumer < <(python3 - <<'PY'
import os,pathlib
cpus=sorted(os.sched_getaffinity(0))
if len(cpus)<2: raise SystemExit('Two allowed logical CPUs are required')
def core(c):
    p=pathlib.Path(f'/sys/devices/system/cpu/cpu{c}/topology')
    try:return ((p/'physical_package_id').read_text(),(p/'core_id').read_text())
    except OSError:return None
first=cpus[0]; other=next((c for c in cpus[1:] if core(first) is not None and core(c)!=core(first)),cpus[1])
print(first,other)
PY
)
producer=${PRODUCER_CPU:-$producer}; consumer=${CONSUMER_CPU:-$consumer}
{ date -u; git rev-parse HEAD; git status --short; uname -a; lscpu; lscpu -e; c++ --version; printf 'producer=%s consumer=%s ops=%s reps=%s seeds=%s rates=%s caps=%s patterns=%s\n' "$producer" "$consumer" "$OPS" "$REPS" "$SEEDS" "$RATES" "$CAPS" "$PATTERNS"; } > "$OUT/environment.txt"
cmake -S apps/queue_load_bench -B "$BUILD" -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1 || { cat "$OUT/configure.log"; exit 1; }
cmake --build "$BUILD" -j 2 > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; exit 1; }
mkdir "$OUT/histograms"
header=mode,pattern,seed,offered_per_sec,capacity,producer_cpu,consumer_cpu,operations,admitted,rejected,elapsed_ns,completed_per_sec,trades,stall_ns
for m in service queue response arrival_late; do for p in p50 p95 p99 p999 p9999 max; do header+=,${m}_${p}_ns; done; done
printf '%s\n' "$header" > "$OUT/smoke.csv"
"$BUILD/apex_queue_load" 20000 1000000 42 final steady 64 "$producer" "$consumer" "$OUT/smoke-histogram.csv" 2000000 >> "$OUT/smoke.csv"
printf 'rep,%s\n' "$header" > "$OUT/runs.csv"
for pattern in $PATTERNS; do
 for seed in $SEEDS; do
  for rate in $RATES; do
   for cap in $CAPS; do
    for ((rep=1;rep<=REPS;rep++)); do
     if ((rep%2)); then modes=(baseline final); else modes=(final baseline); fi
     for mode in "${modes[@]}"; do
      name="$pattern-$seed-$rate-$cap-$rep-$mode"
      result=$("$BUILD/apex_queue_load" "$OPS" "$rate" "$seed" "$mode" "$pattern" "$cap" "$producer" "$consumer" "$OUT/histograms/$name.csv")
      printf '%s,%s\n' "$rep" "$result" >> "$OUT/runs.csv"
     done
    done
    echo "completed $pattern seed=$seed rate=$rate capacity=$cap"
   done
  done
 done
done
python3 scripts/summarize_queue_load.py "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

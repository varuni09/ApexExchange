#!/usr/bin/env bash
# Reproduce matching performance and native correctness on a clean source revision.
set -Eeuo pipefail
export LC_ALL=C
ROOT=$(git -C "$(dirname "${BASH_SOURCE[0]}")" rev-parse --show-toplevel)
cd "$ROOT"
OUT=${1:-$(mktemp -d "${TMPDIR:-/tmp}/apex-evidence.XXXXXX")}
mkdir -p "$OUT"
OUT=$(realpath "$OUT")
if [[ -n $(ls -A "$OUT") ]]; then echo "Output directory must be empty: $OUT" >&2; exit 2; fi
BUILD=$(mktemp -d "${TMPDIR:-/tmp}/apex-build.XXXXXX")
trap 'rm -rf -- "$BUILD"' EXIT
JOBS=${JOBS:-2}
OPS=${OPS:-1000000}
RUNS=${RUNS:-5}
for n in "$JOBS" "$OPS" "$RUNS"; do [[ $n =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS, OPS and RUNS must be positive integers' >&2; exit 2; }; done
# Record local changes rather than implying the revision is a pristine checkout.
git status --short --untracked-files=all > "$OUT/git-status.txt"
if [[ -s "$OUT/git-status.txt" ]]; then echo 'Commit reviewed source changes before producing publishable evidence.' >&2; exit 2; fi
{
  date -u +'%Y-%m-%dT%H:%M:%SZ'
  echo "commit=$(git rev-parse HEAD)"
  echo "environment_label=${APEX_ENVIRONMENT:-unspecified}"
  uname -a
  cat /etc/os-release
  lscpu
  free -h
  cat /proc/loadavg
  command -v systemd-detect-virt >/dev/null && systemd-detect-virt || true
  cmake --version
  "${CXX:-c++}" --version
  echo "ops=$OPS runs=$RUNS jobs=$JOBS"
} > "$OUT/environment.txt"
# Explicit Release build; no modifications to existing build directories.
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DAPEX_BUILD_TESTS=ON -DAPEX_BUILD_BENCHMARKS=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON 2>&1 | tee "$OUT/configure.log"
cmake --build "$BUILD" --parallel "$JOBS" 2>&1 | tee "$OUT/build.log"
cp "$BUILD/compile_commands.json" "$OUT/compile_commands.json"
ctest --test-dir "$BUILD" --output-on-failure --no-tests=error 2>&1 | tee "$OUT/ctest.log"
# Pin to the first allowed logical CPU if taskset is available.
PIN=()
if command -v taskset >/dev/null; then
  CPU=$(awk '/^Cpus_allowed_list:/{print $2}' /proc/self/status | sed 's/[-,].*//')
  if [[ $CPU =~ ^[0-9]+$ ]] && taskset -c "$CPU" true 2>/dev/null; then PIN=(taskset -c "$CPU"); fi
fi
printf 'affinity=%s\n' "${PIN[*]:-uncontrolled}" >> "$OUT/environment.txt"
# Phase 5 baseline and final configurations; alternate order across batches.
for seed in 42 123 2027; do
  for batch in 1 2 3; do
    modes=(baseline final)
    if (( batch % 2 == 0 )); then modes=(final baseline); fi
    for mode in "${modes[@]}"; do
      args=(0 0 0)
      if [[ $mode == final ]]; then args=(100000 1 3); fi
      "${PIN[@]}" "$BUILD/apex_latency_bench" "$OPS" "$RUNS" "$seed" "${args[@]}" | tee "$OUT/latency-${seed}-${batch}-${mode}.txt"
    done
  done
done
"${PIN[@]}" "$BUILD/apex_benchmarks" --benchmark_repetitions=3 --benchmark_out="$OUT/throughput.json" --benchmark_out_format=json 2>&1 | tee "$OUT/throughput.log"
# Whole-process perf counters include setup, warm-up, timing and sorting; not core-only.
if command -v perf >/dev/null; then
  for mode in baseline final; do
    args=(0 0 0)
    if [[ $mode == final ]]; then args=(100000 1 3); fi
    if ! "${PIN[@]}" perf stat -x, -e cycles,instructions,cache-references,cache-misses,branches,branch-misses -- "$BUILD/apex_latency_bench" "$OPS" "$RUNS" 42 "${args[@]}" > "$OUT/perf-${mode}.stdout" 2> "$OUT/perf-${mode}.txt"; then
      echo "Counters unavailable or command failed for $mode; see perf log." >> "$OUT/perf-status.txt"
    else
      echo "perf exited successfully for $mode; inspect unsupported/not-counted events in raw log." >> "$OUT/perf-status.txt"
    fi
  done
else
  echo 'perf not installed; hardware counters not measured.' > "$OUT/perf-status.txt"
fi
python3 scripts/summarize_phase11.py "$OUT" "$RUNS"
(cd "$OUT" && find . -maxdepth 1 -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence directory: $OUT"

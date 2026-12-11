#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
[[ $# == 2 ]] || { echo "usage: $0 <existing-real-itch-evidence-directory> <empty-output-directory>" >&2; exit 2; }
TRACE=$(realpath "$1"); OUT=$(realpath -m "$2"); mkdir -p "$OUT"
[[ -z $(ls -A "$OUT") ]] || { echo 'output directory must be empty' >&2; exit 2; }
# Check previous trace and oracle rather than silently benchmarking different data.
(cd "$TRACE"; sha256sum -c replay-hashes.txt) | tee "$OUT/input-check.log"
cp "$TRACE/trace-meta.json" "$TRACE/replay-hashes.txt" "$OUT/"
read -r CAP INTERVAL < <(python3 - "$TRACE/trace-meta.json" <<'PY'
import json,sys
m=json.load(open(sys.argv[1])); print(max(1,m['peak_buy'],m['peak_sell']),m['checkpoint_interval'])
PY
)
read -r AUTO_SERVER AUTO_CLIENT < <(python3 - <<'PY'
import os
x=sorted(os.sched_getaffinity(0)); print(x[0],x[1] if len(x)>1 else x[0])
PY
)
SERVER_CPU=${SERVER_CPU:-$AUTO_SERVER}; CLIENT_CPU=${CLIENT_CPU:-$AUTO_CLIENT}; REPS=${REPS:-3}; COMMANDS=${COMMANDS:-20000}; RATES=${RATES:-"1000 4000"}; BURST=${BURST:-16}
[[ $REPS =~ ^[1-9][0-9]*$ ]] || exit 2
# Classify conservatively; no automatic claim of bare metal or core isolation.
if grep -qi microsoft /proc/sys/kernel/osrelease; then PLATFORM=WSL2; elif command -v systemd-detect-virt >/dev/null && VIRT=$(systemd-detect-virt 2>/dev/null); then PLATFORM="virtualized:$VIRT"; elif grep -qw hypervisor /proc/cpuinfo; then PLATFORM=virtualized; else PLATFORM=native_candidate_unverified; fi
{
 date -u; git rev-parse HEAD; git status --short; uname -a; lscpu; c++ --version
 echo "platform=$PLATFORM server_cpu=$SERVER_CPU client_cpu=$CLIENT_CPU reps=$REPS commands=$COMMANDS rates=$RATES burst=$BURST"
 echo "trace=$TRACE"; taskset -pc $$; cat /proc/cmdline
 for f in /sys/devices/system/cpu/isolated /sys/devices/system/cpu/nohz_full /proc/sys/kernel/perf_event_paranoid /sys/devices/system/cpu/cpu"$SERVER_CPU"/cpufreq/scaling_governor /sys/devices/system/cpu/cpu"$SERVER_CPU"/cpufreq/scaling_min_freq /sys/devices/system/cpu/cpu"$SERVER_CPU"/cpufreq/scaling_max_freq /sys/devices/system/cpu/cpu"$SERVER_CPU"/topology/thread_siblings_list; do if [[ -r $f ]]; then printf '%s: ' "$f"; cat "$f"; fi; done
} > "$OUT/environment.txt"
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
cmake -S apps/real_itch_bench -B "$BUILD/itch" -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON | tee "$OUT/itch-configure.log"
cmake --build "$BUILD/itch" -j2 | tee "$OUT/itch-build.log"
cp "$BUILD/itch/compile_commands.json" "$OUT/itch-compile-commands.json"
cmake -S apps/persistent_session_lab -B "$BUILD/session" -DCMAKE_BUILD_TYPE=Release -DAPEX_FLAT_BOOK=OFF -DCMAKE_EXPORT_COMPILE_COMMANDS=ON | tee "$OUT/session-configure.log"
cmake --build "$BUILD/session" --target apex_committed_session -j2 | tee "$OUT/session-build.log"
cp "$BUILD/session/compile_commands.json" "$OUT/session-compile-commands.json"
BIN="$BUILD/itch/apex_real_itch"
printf 'backend,rep,events,seconds,events_per_second\n' > "$OUT/pinned.csv"
for ((r=1;r<=REPS;r++)); do
  backends=(native flat); if ((r%2==0)); then backends=(flat native); fi
  for b in "${backends[@]}"; do
    row=$(taskset -c "$SERVER_CPU" "$BIN" "$b" "$TRACE/trace.txt" "$CAP" "$INTERVAL" bench "$BUILD/final.txt")
    cmp "$TRACE/final-oracle.txt" "$BUILD/final.txt"
    printf '%s,%s,%s\n' "$b" "$r" "$row" >> "$OUT/pinned.csv"
  done
done
# External perf counts whole process, including trace load, initialization and final output.
# Keep raw output and failures. Never silently substitute estimates or software counters for PMU.
PERF_BIN=${PERF_BIN:-perf}; mkdir "$OUT/perf"
printf 'backend,rep,status\n' > "$OUT/perf/status.csv"
if command -v "$PERF_BIN" >/dev/null; then
  "$PERF_BIN" --version > "$OUT/perf/version.txt" 2>&1 || true
  for ((r=1;r<=REPS;r++)); do
    backends=(native flat); if ((r%2==0)); then backends=(flat native); fi
    for b in "${backends[@]}"; do
      f="$OUT/perf/$b-$r.csv"
      if taskset -c "$SERVER_CPU" "$PERF_BIN" stat -x ';' -o "$f" -e cycles,instructions,cache-references,cache-misses,branches,branch-misses -- "$BIN" "$b" "$TRACE/trace.txt" "$CAP" "$INTERVAL" bench "$BUILD/final.txt" > "$OUT/perf/$b-$r.stdout" 2> "$OUT/perf/$b-$r.stderr"; then
        cmp "$TRACE/final-oracle.txt" "$BUILD/final.txt"
        printf '%s,%s,exit_zero_check_raw_counter_values\n' "$b" "$r" >> "$OUT/perf/status.csv"
      else printf '%s,%s,unavailable_or_failed\n' "$b" "$r" >> "$OUT/perf/status.csv"; fi
    done
  done
else echo 'perf executable unavailable; no hardware counters claimed' > "$OUT/perf/unavailable.txt"; fi
# Run with distinct logical CPU affinities when available (not a guarantee of separate physical cores).
mkdir "$OUT/bursts"; printf 'rate,status\n' > "$OUT/bursts/status.csv"
for rate in $RATES; do
  [[ $rate =~ ^[1-9][0-9]*$ ]] || exit 2
  if taskset -c "$CLIENT_CPU" python3 apps/hardware_profile/burst.py "$BUILD/session/apex_committed_session" "$OUT/bursts/$rate" --server-cpu "$SERVER_CPU" --commands "$COMMANDS" --rate "$rate" --burst "$BURST" > "$OUT/bursts/$rate.log" 2>&1; then
    echo "$rate,complete" >> "$OUT/bursts/status.csv"
  else echo "$rate,incomplete_or_failed" >> "$OUT/bursts/status.csv"; fi
done
python3 apps/hardware_profile/report.py "$OUT" | tee "$OUT/summary.txt"
# Store raw latency samples but not potentially large disposable journal files.
python3 - "$OUT" <<'PY'
import hashlib,pathlib,sys,zipfile
p=pathlib.Path(sys.argv[1]); files=sorted(x for x in p.rglob('*') if x.is_file() and not x.name.startswith('journal') and x.name not in ('SHA256SUMS','apex-hardware-evidence.zip'))
with (p/'SHA256SUMS').open('w') as f:
 for x in files:f.write(f'{hashlib.sha256(x.read_bytes()).hexdigest()}  {x.relative_to(p)}\n')
with zipfile.ZipFile(p/'apex-hardware-evidence.zip','w',zipfile.ZIP_DEFLATED) as z:
 for x in [p/'SHA256SUMS']+files:z.write(x,x.relative_to(p))
PY
echo "Evidence: $OUT/apex-hardware-evidence.zip"

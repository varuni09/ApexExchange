#!/usr/bin/env bash
# Experiment 009: --pipeline batch cap sweep, plus group-commit reference. Same client/workload as experiment 008.
set -u
BIN=${BIN:-build}
REPS=${REPS:-3}
OUT=${OUT:-docs/experiments/009-batch-size-raw.txt}
mkdir -p "$(dirname "$OUT")"
{
  date; git rev-parse --short HEAD; uptime
  lscpu | grep -E 'Model name|^CPU\(s\)'
  uname -sr
  g++ --version | head -1
  grep CMAKE_BUILD_TYPE "$BIN/CMakeCache.txt"
  echo
  echo "mode,window,rep,commands,cmds_per_s,win_p50_ns,win_p99_ns,win_max_ns,trades,server_summary"
} > "$OUT"
modes=("--group-commit" "--pipeline --batch 16" "--pipeline --batch 64" "--pipeline --batch 256" "--pipeline --batch 1024" "--pipeline --batch 4096")
for w in 64 1024; do
  for mode in "${modes[@]}"; do
    for rep in $(seq 1 "$REPS"); do
      J=$(mktemp -u /tmp/apex_b9_XXXXXX.journal)
      # shellcheck disable=SC2086
      "$BIN/apex_exchange_server" 0 "$J" $mode > "$J.log" 2>&1 &
      spid=$!
      port=""
      for _ in $(seq 1 200); do
        port=$(sed -n 's/^listening on 127.0.0.1:\([0-9]*\).*/\1/p' "$J.log")
        [ -n "$port" ] && break; sleep 0.05
      done
      line=$(timeout 300 "$BIN/apex_pipeline_client" "$port" 200000 42 "$w" 2>&1 | tail -1)
      [ -z "$line" ] && line="TIMEOUT_OR_ERROR"
      kill -INT $spid; wait $spid 2>/dev/null
      summ=$(grep "pipeline:" "$J.log" | tr ' ' '_')
      echo "${mode// /_},$w,$rep,200000,$line,${summ:-none}" | tee -a "$OUT"
      rm -f "$J" "$J.log"
    done
  done
done

#!/usr/bin/env bash
# Compares --group-commit (server thread syncs) vs --pipeline (journal thread syncs) with apex_pipeline_client.
set -u
BIN=${BIN:-build}
REPS=${REPS:-3}
OUT=${OUT:-docs/experiments/008-pipeline-mode-raw.txt}
mkdir -p "$(dirname "$OUT")"
{
  date; git rev-parse --short HEAD; uptime
  lscpu | grep -E 'Model name|^CPU\(s\)'
  free -h | head -2
  uname -sr
  g++ --version | head -1
  grep CMAKE_BUILD_TYPE "$BIN/CMakeCache.txt"
  echo
  echo "mode,window,rep,commands,cmds_per_s,win_p50_ns,win_p99_ns,win_max_ns,trades"
} > "$OUT"
for mode in --group-commit --pipeline; do
  for w in 1 64 1024; do
    n=200000; [ "$w" -eq 1 ] && n=20000
    for rep in $(seq 1 "$REPS"); do
      J=$(mktemp -u /tmp/apex_bp_XXXXXX.journal)
      "$BIN/apex_exchange_server" 0 "$J" "$mode" > "$J.log" 2>&1 &
      spid=$!
      port=""
      for _ in $(seq 1 200); do
        port=$(sed -n 's/^listening on 127.0.0.1:\([0-9]*\).*/\1/p' "$J.log")
        [ -n "$port" ] && break; sleep 0.05
      done
      line=$(timeout 300 "$BIN/apex_pipeline_client" "$port" "$n" 42 "$w" 2>&1 | tail -1)
      [ -z "$line" ] && line="TIMEOUT_OR_ERROR"
      kill -INT $spid; wait $spid 2>/dev/null
      echo "$mode,$w,$rep,$n,$line" | tee -a "$OUT"
      rm -f "$J" "$J.log"
    done
  done
done

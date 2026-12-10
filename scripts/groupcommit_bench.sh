#!/usr/bin/env bash
# Phase 6c+: group commit vs buffered vs sync-per-command. Needs build-rel.
set -u
cd "$(dirname "$0")/.."
BIN=build-rel
J=$HOME/apex_gc_bench.journal
echo "date: $(date -Iseconds)"
echo "cpu: $(lscpu | grep 'Model name' | sed 's/.*: *//')"
echo "kernel: $(uname -r)"
echo "compiler: $(g++ --version | head -1)"
echo "fs of ~: $(df -T ~ | tail -1 | awk '{print $2}')"
echo "load: $(cut -d' ' -f1-3 /proc/loadavg)"
echo "seed 42; commands per run vary by cell (third field of the config)"
echo "cols: mode,window,run,cmds_per_s,win_p50_ns,win_p99_ns,win_max_ns,trades"
for batch in 1 2 3; do
  echo "== batch $batch"
  for cfg in buffered:1:100000 buffered:1000:100000 groupcommit:1:10000 groupcommit:10:100000 groupcommit:100:100000 groupcommit:1000:100000 sync1:1000:10000; do
    IFS=: read -r mode W n <<<"$cfg"
    case $mode in
      buffered) ARGS=() ;;
      groupcommit) ARGS=(--group-commit) ;;
      sync1) ARGS=(--sync-every 1) ;;
    esac
    for run in 0 1 2 3 4 5; do
      rm -f "$J"
      $BIN/apex_exchange_server 9100 "$J" ${ARGS[@]+"${ARGS[@]}"} > /dev/null & SP=$!
      sleep 0.5
      line=$($BIN/apex_pipeline_client 9100 "$n" 42 "$W") || { echo "run failed: $cfg"; kill -INT $SP; wait $SP; exit 1; }
      kill -INT $SP; wait $SP
      if [ $run -eq 0 ]; then echo "warmup,$mode,$W,$line"; else echo "$mode,$W,$run,$line"; fi
    done
  done
done
rm -f "$J"

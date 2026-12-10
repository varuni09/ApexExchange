#!/usr/bin/env bash
# Phase 6c: pipelined throughput vs window size and journal sync policy. Run from anywhere; needs build-rel.
set -u
cd "$(dirname "$0")/.."
BIN=build-rel
J=$HOME/apex_pipe_bench.journal
echo "date: $(date -Iseconds)"
echo "cpu: $(lscpu | grep 'Model name' | sed 's/.*: *//')"
echo "kernel: $(uname -r)"
echo "compiler: $(g++ --version | head -1)"
echo "fs of ~: $(df -T ~ | tail -1 | awk '{print $2}')"
echo "load: $(cut -d' ' -f1-3 /proc/loadavg)"
echo "seed 42; buffered/sync100: 100000 commands per run; sync1: 10000 commands per run"
echo "cols: mode,window,run,cmds_per_s,win_p50_ns,win_p99_ns,win_max_ns,trades"
for batch in 1 2 3; do
  echo "== batch $batch"
  for cfg in buffered:100000:0 sync100:100000:100 sync1:10000:1; do
    IFS=: read -r mode n sync <<<"$cfg"
    for W in 1 10 100 1000; do
      for run in 0 1 2 3 4 5; do
        rm -f "$J"
        if [ "$sync" = 0 ]; then
          $BIN/apex_exchange_server 9100 "$J" > /dev/null & SP=$!
        else
          $BIN/apex_exchange_server 9100 "$J" --sync-every "$sync" > /dev/null & SP=$!
        fi
        sleep 0.5
        line=$($BIN/apex_pipeline_client 9100 "$n" 42 "$W") || { echo "run failed: $cfg W=$W"; kill -INT $SP; wait $SP; exit 1; }
        kill -INT $SP; wait $SP
        if [ $run -eq 0 ]; then echo "warmup,$mode,$W,$line"; else echo "$mode,$W,$run,$line"; fi
      done
    done
  done
done
rm -f "$J"

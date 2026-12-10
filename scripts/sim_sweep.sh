#!/usr/bin/env bash
# Market-maker half-spread sweep over many seeds: raw lines plus a per-half summary.
BIN=${BIN:-build}; SEEDS=${SEEDS:-20}; STEPS=${STEPS:-200000}; OUT=${OUT:-docs/experiments/010-mm-spread-raw.txt}
mkdir -p "$(dirname "$OUT")"; : > "$OUT"
for h in 100 300 1000 3000 10000; do
  for s in $(seq 1 "$SEEDS"); do
    r=$("$BIN/apex_strategy_sim" "$s" "$STEPS" "$h" 5 | grep market-maker)
    echo "half=$h seed=$s $(echo "$r" | awk '{print $2, $4, $7}')" >> "$OUT"
  done
done
for h in 100 300 1000 3000 10000; do
  grep "^half=$h " "$OUT" | sed 's/.*final_equity=//' | sort -n | awk -v h=$h '{a[NR]=$1; if ($1>0) p++} END {printf "half=%s n=%d median=%d min=%d max=%d profitable=%d\n", h, NR, a[int((NR+1)/2)], a[1], a[NR], p}'
done | tee -a "$OUT"

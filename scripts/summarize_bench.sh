#!/usr/bin/env bash
# usage: summarize_bench.sh <raw.txt>  -> median/min/max cmds_per_s per (mode,window)
f=$1
grep '^--' "$f" | cut -d, -f1,2 | sort -u | while IFS=, read -r mode win; do
  vals=$(grep "^$mode,$win," "$f" | cut -d, -f5 | sort -n)
  n=$(echo "$vals" | wc -l)
  echo "$mode window=$win n=$n median=$(echo "$vals" | sed -n "$(( (n+1)/2 ))p") min=$(echo "$vals" | head -1) max=$(echo "$vals" | tail -1)"
done

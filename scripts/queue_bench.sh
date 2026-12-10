#!/usr/bin/env bash
# Experiment 007: SPSC ring vs mutex+condvar queue. Needs build-rel. Machine idle.
# CPU_A / CPU_B choose the two pinned cores (default 0 and 2; check `lscpu -e` that they are different physical cores).
set -u
cd "$(dirname "$0")/.."
BIN=build-rel/apex_queue_bench
A=${CPU_A:-0}
B=${CPU_B:-2}
echo "date: $(date -Iseconds)"
echo "cpu: $(lscpu | grep 'Model name' | sed 's/.*: *//')"
echo "ram: $(free -h | awk '/Mem:/{print $2}')"
echo "nproc: $(nproc)"
echo "kernel: $(uname -r)"
echo "compiler: $(g++ --version | head -1)"
echo "build type: $(grep -m1 '^CMAKE_BUILD_TYPE' build-rel/CMakeCache.txt)"
echo "load: $(cut -d' ' -f1-3 /proc/loadavg)"
echo "pinned cpus: $A $B"
lscpu -e
echo "queue capacity 1024 (uint64_t items); throughput count 10000000; pingpong count 200000"
echo "cols: queue,test,pinning,run,values   (throughput: items_per_s; pingpong: one-way p50_ns,p99_ns,p999_ns,max_ns)"
for batch in 1 2 3; do
  echo "== batch $batch"
  for q in spsc mutex; do
    for t in throughput:10000000 pingpong:200000; do
      test=${t%%:*}; n=${t##*:}
      for pinning in pinned unpinned; do
        if [ $pinning = pinned ]; then pa=$A; pb=$B; else pa=-1; pb=-1; fi
        for run in 0 1 2 3 4 5; do
          line=$($BIN $q $test $n $pa $pb) || { echo "run failed: $q $test $pinning"; exit 1; }
          if [ $run -eq 0 ]; then echo "warmup,$q,$test,$pinning,$line"; else echo "$q,$test,$pinning,$run,$line"; fi
        done
      done
    done
  done
done

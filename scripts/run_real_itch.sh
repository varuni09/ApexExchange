#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
LAB="$ROOT/apps/real_itch_bench"
if [[ $# != 3 ]]; then echo "usage: $0 <length-prefixed-ITCH.gz|--fixture> <symbol> <new-output-directory>" >&2; exit 2; fi
SOURCE=$1; SYMBOL=$2; OUT=$(realpath -m "$3")
mkdir -p "$OUT"
if [[ -n $(ls -A "$OUT") ]]; then echo 'output directory must be empty' >&2; exit 2; fi
REPS=${REPS:-3}; INTERVAL=${INTERVAL:-100000}; [[ $REPS =~ ^[1-9][0-9]*$ ]] || exit 2
if [[ $SOURCE == --fixture ]]; then
  SOURCE="$OUT/fixture.itch"; python3 "$LAB/fixture.py" "$SOURCE"; SYMBOL=APEX; INTERVAL=3; KIND=synthetic_fixture
else SOURCE=$(realpath "$SOURCE"); KIND=historical_input_user_supplied; fi
{
 date -u; git -C "$ROOT" rev-parse HEAD; uname -a; c++ --version; lscpu; echo "kind=$KIND symbol=$SYMBOL reps=$REPS interval=$INTERVAL CPU=${CPU:-unpinned}"; sha256sum "$SOURCE"
} > "$OUT/environment.txt"
python3 "$LAB/normalize.py" "$SOURCE" "$SYMBOL" "$OUT" --interval "$INTERVAL" | tee "$OUT/normalize.log"
CAP=$(python3 -c 'import json,sys;m=json.load(open(sys.argv[1]));print(max(1,m["peak_buy"],m["peak_sell"]))' "$OUT/trace-meta.json")
BUILD=$(mktemp -d /tmp/apex-real-itch-build.XXXXXX); trap 'rm -rf "$BUILD"' EXIT
cmake -S "$LAB" -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release | tee "$OUT/configure.log"
cmake --build "$BUILD/release" -j2 | tee "$OUT/build.log"
BIN="$BUILD/release/apex_real_itch"
PIN=(); if [[ -n ${CPU:-} ]]; then PIN=(taskset -c "$CPU"); fi
# Untimed correctness runs: every decoded action, periodic independent FIFO checkpoints, exact final state.
for backend in native flat; do
  for rep in 1 2; do
    "$BIN" "$backend" "$OUT/trace.txt" "$CAP" "$INTERVAL" verify "$OUT/$backend-$rep.txt" > "$OUT/$backend-$rep.log"
    cmp "$OUT/oracle.txt" "$OUT/$backend-$rep.txt"
  done
done
# Extract independent final checkpoint; keep output outside timed loop.
python3 - "$OUT/oracle.txt" "$OUT/final-oracle.txt" <<'PY'
import sys
last=[]
with open(sys.argv[1]) as f:
 for line in f:
  if line.startswith('@ '): last=[line]
  elif not line.startswith('! '): last.append(line)
open(sys.argv[2],'w').writelines(last)
PY
printf 'backend,rep,events,seconds,events_per_second\n' > "$OUT/bench.csv"
for ((r=1;r<=REPS;r++)); do
  backends=(native flat); if ((r%2==0)); then backends=(flat native); fi
  for backend in "${backends[@]}"; do
    row=$("${PIN[@]}" "$BIN" "$backend" "$OUT/trace.txt" "$CAP" "$INTERVAL" bench "$OUT/final-$backend.txt")
    cmp "$OUT/final-oracle.txt" "$OUT/final-$backend.txt"
    printf '%s,%s,%s\n' "$backend" "$r" "$row" >> "$OUT/bench.csv"
  done
done
if [[ $KIND == synthetic_fixture ]]; then
 cmake -S "$LAB" -B "$BUILD/san" -DCMAKE_BUILD_TYPE=Debug -DAPEX_SANITIZE=ON | tee "$OUT/san-configure.log"
 cmake --build "$BUILD/san" -j2 | tee "$OUT/san-build.log"
 for backend in native flat; do
  "$BUILD/san/apex_real_itch" "$backend" "$OUT/trace.txt" "$CAP" "$INTERVAL" verify "$OUT/san-$backend.txt" > "$OUT/san-$backend.log"
  cmp "$OUT/oracle.txt" "$OUT/san-$backend.txt"
 done
 # Fail closed on truncation, no end marker, and invalid selected-symbol reductions.
 python3 "$LAB/test_normalize.py" "$SOURCE" "$OUT" | tee "$OUT/decoder-tests.log"
fi
python3 "$LAB/report.py" "$OUT" "$KIND" | tee "$OUT/summary.txt"
# Preserve hashes but avoid packaging potentially large raw and trace/output files.
(cd "$OUT"; sha256sum oracle.txt native-1.txt native-2.txt flat-1.txt flat-2.txt trace.txt final-oracle.txt > replay-hashes.txt; files=(environment.txt trace-meta.json normalize.log configure.log build.log bench.csv summary.txt replay-hashes.txt *-1.log *-2.log); if [[ $KIND == synthetic_fixture ]]; then files+=(san-configure.log san-build.log san-native.log san-flat.log decoder-tests.log); fi; sha256sum "${files[@]}" > SHA256SUMS)
python3 - "$OUT" <<'PY'
import pathlib,sys,zipfile
p=pathlib.Path(sys.argv[1]); names=['SHA256SUMS']+[line.split(maxsplit=1)[1].strip() for line in (p/'SHA256SUMS').read_text().splitlines()]
with zipfile.ZipFile(p/'apex-real-itch-evidence.zip','w',zipfile.ZIP_DEFLATED) as z:
 for n in names:z.write(p/n,n)
PY
echo "Evidence: $OUT/apex-real-itch-evidence.zip"

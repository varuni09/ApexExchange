#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
OUT=$(realpath -m "${1:?usage: run_adversarial.sh NEW_OUTPUT_DIR}"); mkdir -p "$OUT"
if [[ -n $(ls -A "$OUT") ]]; then echo 'Output directory must be empty' >&2; exit 1; fi
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
LAB=apps/adversarial_lab
PY=${PYTHON:-python3}; CLANG=${CLANGXX:-clang++}; RUNS=${FUZZ_RUNS:-100000}; ITRUNS=${ITCH_RUNS:-10000}; MODE=${ITCH_FUZZ:-auto}
{ date -u; git rev-parse HEAD; git status --short; uname -a; "$CLANG" --version; "$PY" --version; } > "$OUT/environment.txt"
cp -a "$LAB/corpus" "$WORK/corpus"
"$CLANG" -std=c++20 -O1 -g -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -Iinclude "$LAB/fuzz_wire.cpp" -o "$WORK/wire" > "$OUT/fuzz-build.log" 2>&1
mkdir "$OUT/crashes"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 "$WORK/wire" "$WORK/corpus/wire" -runs="$RUNS" -max_len=16384 -artifact_prefix="$OUT/crashes/" > "$OUT/fuzz-wire.log" 2>&1
# Python coverage-guided fuzzing via Atheris; fallback is explicitly labelled.
if [[ "$MODE" != smoke ]] && "$PY" -c 'import atheris' 2>/dev/null; then
    "$PY" -c 'import importlib.metadata; print(importlib.metadata.version("atheris"))' > "$OUT/atheris-version.txt"
    timeout 300 "$PY" "$LAB/fuzz_itch.py" "$WORK/corpus/itch" -runs="$ITRUNS" -max_len=65536 -artifact_prefix="$OUT/crashes/" > "$OUT/fuzz-itch.log" 2>&1
    echo 'coverage-guided Python ITCH adapter fuzz: PASS' > "$OUT/itch-status.txt"
elif [[ "$MODE" == required ]]; then echo 'Atheris required but unavailable' >&2; exit 1
else
    "$PY" "$LAB/itch_smoke.py" "$WORK/corpus/itch" "$ITRUNS" > "$OUT/fuzz-itch.log"
    echo 'coverage-guided Python ITCH adapter fuzz: NOT RUN; deterministic mutation smoke only' > "$OUT/itch-status.txt"
fi
"$PY" "$LAB/queue_model.py" > "$OUT/queue-model.log"
# Extract exactly the implementation under test, not a handwritten copy.
"$PY" - "$WORK/ring_under_test.hpp" <<'PY'
from pathlib import Path
import sys
p=Path('apps/live_shard_lab/main.cpp').read_text();a=p.index('struct alignas(64) Ring {');b=p.index('\n};',a)+3
Path(sys.argv[1]).write_text(p[a:b]+'\n')
PY
cp "$WORK/ring_under_test.hpp" "$OUT/ring-under-test.hpp"
${CXX:-g++} -std=c++20 -O2 -pthread -I"$WORK" "$LAB/queue_stress.cpp" -o "$WORK/stress"
timeout 60 "$WORK/stress" > "$OUT/queue-stress.log"
if command -v herd7 >/dev/null; then
    herd7 -version > "$OUT/herd-version.txt" 2>&1
    for f in publish reuse relaxed; do herd7 "$LAB/litmus/$f.litmus" > "$OUT/herd-$f.log" 2>&1; done
    grep -q 'Observation .* Never' "$OUT/herd-publish.log"
    grep -q 'Observation .* Never' "$OUT/herd-reuse.log"
    grep -q 'Observation .* Sometimes' "$OUT/herd-relaxed.log"
    echo 'C11 publication/reuse litmus and relaxed negative control: PASS' > "$OUT/herd-status.txt"
else echo 'C11 litmus: NOT RUN (herd7 unavailable); abstract model and native stress only' > "$OUT/herd-status.txt"; fi
${CC:-cc} -shared -fPIC -O2 -Wall -Wextra -Werror "$LAB/sync_fault.c" -o "$WORK/fault.so"
cmake -S apps/persistent_session_lab -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1
cmake --build "$WORK/build" --target apex_committed_session apex_fenced_session -j2 > "$OUT/build.log" 2>&1
BIN="$WORK/build/apex_committed_session"
timeout 60 "$PY" "$LAB/test_sync_fault.py" "$BIN" "$WORK/fault.so" > "$OUT/sync-fault.log" 2>&1
timeout 60 "$PY" apps/persistent_session_lab/test_session.py "$BIN" --rounds 100 > "$OUT/tcp-regression.log" 2>&1
{ echo 'PASS C++ libFuzzer TCP frame, OUCH and Soup login decoder'; cat "$OUT/itch-status.txt" "$OUT/herd-status.txt"; cat "$OUT/queue-model.log" "$OUT/queue-stress.log" "$OUT/sync-fault.log" "$OUT/tcp-regression.log"; echo 'Physical power loss / block-level write loss: NOT TESTED'; } | tee "$OUT/summary.txt"
(cd "$OUT"; find . -type f ! -name SHA256SUMS ! -name apex-adversarial-evidence.zip -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS; "$PY" - <<'PY'
import pathlib,zipfile
with zipfile.ZipFile('apex-adversarial-evidence.zip','w',zipfile.ZIP_DEFLATED) as z:
    for p in sorted(pathlib.Path('.').rglob('*')):
        if p.is_file() and p.name!='apex-adversarial-evidence.zip':z.write(p,p.as_posix())
PY
)
echo "Evidence: $OUT/apex-adversarial-evidence.zip"

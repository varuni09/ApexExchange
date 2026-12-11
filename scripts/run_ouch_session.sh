#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-session.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
ROUNDS=${ROUNDS:-1000}; SAN_ROUNDS=${SAN_ROUNDS:-100}
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; echo "ROUNDS=$ROUNDS SAN_ROUNDS=$SAN_ROUNDS"; } > "$OUT/environment.txt"
for mode in release sanitized; do
  if [[ $mode == release ]]; then cfg=Release; san=OFF; rounds=$ROUNDS; else cfg=Debug; san=ON; rounds=$SAN_ROUNDS; fi
  cmake -S apps/ouch_session_lab -B "$BUILD/$mode" -DCMAKE_BUILD_TYPE="$cfg" -DAPEX_OUCH_SANITIZE="$san" 2>&1 | tee "$OUT/$mode-configure.log"
  cmake --build "$BUILD/$mode" -j2 2>&1 | tee "$OUT/$mode-build.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 python3 apps/ouch_session_lab/test_session.py "$BUILD/$mode/apex_ouch_session_lab" --rounds "$rounds" 2>&1 | tee "$OUT/$mode-test.log"
done
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

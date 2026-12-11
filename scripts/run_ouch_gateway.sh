#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-ouch.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
OPS=${OPS:-100000}; SAN_OPS=${SAN_OPS:-10000}
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; echo "OPS=$OPS SAN_OPS=$SAN_OPS"; } > "$OUT/environment.txt"
cmake -S apps/ouch_gateway_lab -B "$BUILD/release" -DCMAKE_BUILD_TYPE=Release 2>&1 | tee "$OUT/configure.log"
cmake --build "$BUILD/release" -j2 2>&1 | tee "$OUT/build.log"
"$BUILD/release/apex_ouch_gateway_lab" "$OPS" | tee "$OUT/verification.log"
cmake -S apps/ouch_gateway_lab -B "$BUILD/sanitized" -DCMAKE_BUILD_TYPE=Debug -DAPEX_OUCH_SANITIZE=ON 2>&1 | tee "$OUT/sanitizer-configure.log"
cmake --build "$BUILD/sanitized" -j2 2>&1 | tee "$OUT/sanitizer-build.log"
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$BUILD/sanitized/apex_ouch_gateway_lab" "$SAN_OPS" 2>&1 | tee "$OUT/sanitized.log"
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d /tmp/apex-persistent.XXXXXX)}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
[[ -z $(ls -A "$OUT") ]] || { echo 'Output directory must be empty' >&2; exit 2; }
BUILD=$(mktemp -d); trap 'rm -rf "$BUILD"' EXIT
ROUNDS=${ROUNDS:-30}; SAN_ROUNDS=${SAN_ROUNDS:-5}; TCP_ROUNDS=${TCP_ROUNDS:-1000}; SAN_TCP_ROUNDS=${SAN_TCP_ROUNDS:-100}; REPLICA_ROUNDS=${REPLICA_ROUNDS:-1000}; SAN_REPLICA_ROUNDS=${SAN_REPLICA_ROUNDS:-100}
FLAT_OPS=${FLAT_OPS:-100000}; SAN_FLAT_OPS=${SAN_FLAT_OPS:-10000}
{ date -u; git rev-parse HEAD; git status --short; uname -a; c++ --version; echo "ROUNDS=$ROUNDS SAN_ROUNDS=$SAN_ROUNDS TCP_ROUNDS=$TCP_ROUNDS SAN_TCP_ROUNDS=$SAN_TCP_ROUNDS REPLICA_ROUNDS=$REPLICA_ROUNDS SAN_REPLICA_ROUNDS=$SAN_REPLICA_ROUNDS FLAT_OPS=$FLAT_OPS SAN_FLAT_OPS=$SAN_FLAT_OPS APEX_FLAT_BOOK=ON"; } > "$OUT/environment.txt"
for mode in release sanitized; do
  if [[ $mode == release ]]; then cfg=Release; san=OFF; rounds=$ROUNDS; tcp=$TCP_ROUNDS; replica=$REPLICA_ROUNDS; flat=$FLAT_OPS; else cfg=Debug; san=ON; rounds=$SAN_ROUNDS; tcp=$SAN_TCP_ROUNDS; replica=$SAN_REPLICA_ROUNDS; flat=$SAN_FLAT_OPS; fi
  cmake -S apps/persistent_session_lab -B "$BUILD/$mode" -DCMAKE_BUILD_TYPE="$cfg" -DAPEX_OUCH_SANITIZE="$san" -DAPEX_FLAT_BOOK=ON 2>&1 | tee "$OUT/$mode-configure.log"
  cmake --build "$BUILD/$mode" -j2 2>&1 | tee "$OUT/$mode-build.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 "$BUILD/$mode/apex_flat_differential" "$flat" 2>&1 | tee "$OUT/$mode-flat-differential.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_session.py "$BUILD/$mode/apex_persistent_session_lab" --rounds "$tcp" 2>&1 | tee "$OUT/$mode-tcp.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_recovery.py "$BUILD/$mode/apex_persistent_session_lab" --rounds "$rounds" 2>&1 | tee "$OUT/$mode-recovery.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_session.py "$BUILD/$mode/apex_sequenced_session" --rounds "$tcp" 2>&1 | tee "$OUT/$mode-sequenced-tcp.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_sequenced.py "$BUILD/$mode/apex_sequenced_session" --legacy "$BUILD/$mode/apex_persistent_session_lab" 2>&1 | tee "$OUT/$mode-sequenced-recovery.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_session.py "$BUILD/$mode/apex_committed_session" --rounds "$tcp" 2>&1 | tee "$OUT/$mode-committed-tcp.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_committed.py "$BUILD/$mode/apex_committed_session" --legacy "$BUILD/$mode/apex_sequenced_session" 2>&1 | tee "$OUT/$mode-committed-recovery.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_session.py "$BUILD/$mode/apex_snapshot_session" --rounds "$tcp" 2>&1 | tee "$OUT/$mode-snapshot-tcp.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_snapshot.py "$BUILD/$mode/apex_snapshot_session" 2>&1 | tee "$OUT/$mode-snapshot-recovery.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_replica.py "$BUILD/$mode/apex_replicated_session" --rounds "$replica" 2>&1 | tee "$OUT/$mode-replica.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_fenced.py "$BUILD/$mode/apex_fenced_session" --rounds "$replica" 2>&1 | tee "$OUT/$mode-fenced.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_events.py "$BUILD/$mode/apex_replicated_session" "$BUILD/$mode/apex_export_reference" --rounds "$tcp" --output "$OUT/$mode-events.txt" 2>&1 | tee "$OUT/$mode-events.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_soup.py "$BUILD/$mode/apex_fenced_session" --replica "$BUILD/$mode/apex_replicated_session" --rounds "$replica" 2>&1 | tee "$OUT/$mode-soup.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_mold.py "$BUILD/$mode/apex_fenced_session" "$BUILD/$mode/apex_export_reference" --replica "$BUILD/$mode/apex_replicated_session" --rounds "$tcp" --output "$OUT/$mode-mold.bin" 2>&1 | tee "$OUT/$mode-mold.log"
  ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 timeout 300 python3 apps/persistent_session_lab/test_ouch_output.py "$BUILD/$mode/apex_fenced_session" --replica "$BUILD/$mode/apex_replicated_session" --rounds "$replica" --output "$OUT/$mode-ouch-output.bin" 2>&1 | tee "$OUT/$mode-ouch-output.log"
done
(cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Evidence: $OUT"

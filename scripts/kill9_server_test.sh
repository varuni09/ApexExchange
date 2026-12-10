#!/usr/bin/env bash
# Real-process kill -9 test of apex_exchange_server --pipeline.
# Pass criteria per round: journal holds every order the client got an ack for (in order, byte-correct),
# and a restarted server recovers at least that many records.
# Limit: kill -9 keeps the OS page cache, so this shows write-before-ack ordering, not power-loss durability.
set -u
BIN=${BIN:-build}
ROUNDS=${ROUNDS:-10}
N=${N:-2000000}
T=$(mktemp -d)
fails=0

wait_port() {  # $1 = log file
  local p=""
  for _ in $(seq 1 200); do
    p=$(sed -n 's/^listening on 127.0.0.1:\([0-9]*\).*/\1/p' "$1")
    [ -n "$p" ] && { echo "$p"; return 0; }
    sleep 0.05
  done
  return 1
}

for r in $(seq 1 "$ROUNDS"); do
  J="$T/j$r.journal"
  "$BIN/apex_exchange_server" 0 "$J" --pipeline > "$T/srv$r.log" 2>&1 &
  spid=$!
  port=$(wait_port "$T/srv$r.log") || { echo "round $r: server did not start"; cat "$T/srv$r.log"; fails=$((fails+1)); kill -9 $spid 2>/dev/null; continue; }
  "$BIN/apex_kill9_client" run "$port" "$N" > "$T/cli$r.log" 2>"$T/cli$r.err" &
  cpid=$!
  sleep "0.$((RANDOM % 7 + 3))"
  kill -9 $spid 2>/dev/null
  wait $spid 2>/dev/null
  wait $cpid; crc=$?
  acked=$(sed -n 's/^ACKED \([0-9]*\)$/\1/p' "$T/cli$r.log")
  acked=${acked:-0}
  if [ "$crc" -ne 0 ] || [ "$acked" -eq 0 ]; then
    echo "round $r: FAIL client rc=$crc acked=$acked"; cat "$T/cli$r.err"; fails=$((fails+1)); continue
  fi
  if ! "$BIN/apex_kill9_client" verify "$J" "$acked" > "$T/ver$r.log" 2>&1; then
    echo "round $r: FAIL journal check"; cat "$T/ver$r.log"; fails=$((fails+1)); continue
  fi
  "$BIN/apex_exchange_server" 0 "$J" --pipeline > "$T/rec$r.log" 2>&1 &
  rpid=$!
  wait_port "$T/rec$r.log" >/dev/null || { echo "round $r: FAIL restart"; cat "$T/rec$r.log"; fails=$((fails+1)); kill -9 $rpid 2>/dev/null; continue; }
  kill -TERM $rpid; wait $rpid 2>/dev/null
  rec=$(sed -n 's/^recovered \([0-9]*\) journal records.*/\1/p' "$T/rec$r.log")
  if [ -z "$rec" ] || [ "$rec" -lt "$acked" ]; then
    echo "round $r: FAIL recovered=${rec:-none} < acked=$acked"; fails=$((fails+1)); continue
  fi
  echo "round $r: PASS acked=$acked recovered=$rec"
done
rm -rf "$T"
echo "failures: $fails / $ROUNDS"
[ "$fails" -eq 0 ]

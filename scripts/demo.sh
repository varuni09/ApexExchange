#!/usr/bin/env bash
# Screen-recording demo. Press Enter to advance each step. Needs a Release build in ./build.
cd "$(dirname "$0")/.."
BIN=build
J=/tmp/apex_demo.journal
PORT=9300
step() { echo; echo "=== $1"; read -r -p "[Enter] " _; }

step "1. Test suite (unit, differential vs reference engine, recovery, kill -9, TSan job runs in CI)"
ctest --test-dir $BIN --output-on-failure | tail -4

step "2. Matching demo"
$BIN/apex_exchange

step "3. Start the TCP server in --pipeline mode (acks held until the journal is durable)"
rm -f $J
$BIN/apex_exchange_server $PORT $J --pipeline & SP=$!
sleep 1

step "4. Send 20,000 commands over TCP (prints one CSV line: cmds/s, rtt percentiles, engine percentiles, trade count; exits non-zero if trades differ from the in-process engine)"
$BIN/apex_trading_client $PORT 20000 42; echo "client exit code: $?"

step "5. kill -9 the server"
kill -9 $SP; wait $SP 2>/dev/null
ls -la $J

step "6. Restart on the same journal: the book is rebuilt by replay"
$BIN/apex_exchange_server $PORT $J --pipeline & SP=$!
sleep 1
kill -INT $SP; wait $SP 2>/dev/null

step "7. Strategy simulator: market maker, half-spread 3000 ticks, seed 1 (synthetic flow only)"
$BIN/apex_strategy_sim 1 200000 3000 5

echo; echo "Done. Reports: docs/engineering-reports, docs/experiments, docs/reliability.md"

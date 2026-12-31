#!/usr/bin/env bash
# Verify a CLI --scan requested during this 8 s join is answered before the
# CLI's 20 s timeout, and that the app loop keeps running and finishes the join.
# A join that lasts longer than 20 s may time out with the CLI's readable
# timeout message; that is the accepted shared CLI design.
set -euo pipefail

WHYFY_BIN=$1
WORK_DIR=$2
BASE="$WORK_DIR/app-join-scan"
rm -rf "$BASE"
mkdir -p "$BASE/config/whyfy" "$BASE/state" "$BASE/run" "$BASE/home"
chmod 700 "$BASE/run"

export XDG_CONFIG_HOME="$BASE/config"
export XDG_STATE_HOME="$BASE/state"
export XDG_RUNTIME_DIR="$BASE/run"
export HOME="$BASE/home"

STATUS="$XDG_STATE_HOME/whyfy/status.txt"
LOG="$XDG_STATE_HOME/whyfy/logs/whyfy.log"

cat > "$BASE/config/whyfy/config.json" <<'JSON'
{
  "whitelist": []
}
JSON

"$WHYFY_BIN" > "$BASE/app.out" 2>&1 &
APP_PID=$!
cleanup_app() {
    if kill -0 "$APP_PID" 2>/dev/null; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
}
trap cleanup_app EXIT

joined=0
for _ in $(seq 1 150); do
    if [ -f "$LOG" ] && grep -q 'reconnecting to whyfy-test-a: not connected' "$LOG"; then
        joined=1
        break
    fi
    if ! kill -0 "$APP_PID" 2>/dev/null; then
        echo "FAIL: Whyfy exited before starting join" >&2
        cat "$BASE/app.out" >&2 || true
        exit 1
    fi
    sleep 0.1
done
if [ "$joined" -ne 1 ]; then
    echo "FAIL: Whyfy did not start the delayed join" >&2
    cat "$BASE/app.out" >&2 || true
    [ -f "$LOG" ] && tail -40 "$LOG" >&2 || true
    exit 1
fi

t0=$(date +%s%3N)
if ! timeout 20 "$WHYFY_BIN" --scan > "$BASE/scan.out" 2> "$BASE/scan.err"; then
    echo "FAIL: --scan during join failed or exceeded 20 s" >&2
    cat "$BASE/scan.err" >&2 || true
    cat "$BASE/app.out" >&2 || true
    [ -f "$LOG" ] && tail -40 "$LOG" >&2 || true
    exit 1
fi
elapsed=$(( $(date +%s%3N) - t0 ))
cat "$BASE/scan.out"
echo "app.cli_scan_during_join_ms=$elapsed"
if [ "$elapsed" -ge 20000 ]; then
    echo "FAIL: --scan during join took ${elapsed} ms" >&2
    exit 1
fi
grep -q 'whyfy-test-a' "$BASE/scan.out"
kill -0 "$APP_PID"

connected=0
for _ in $(seq 1 100); do
    if [ -f "$STATUS" ] && grep -q '^ssid: whyfy-test-a$' "$STATUS" &&
       grep -q 'reconnected to whyfy-test-a' "$LOG"; then
        connected=1
        break
    fi
    sleep 0.1
done
if [ "$connected" -ne 1 ]; then
    echo "FAIL: app did not finish joining after answering --scan" >&2
    [ -f "$STATUS" ] && cat "$STATUS" >&2 || true
    [ -f "$LOG" ] && tail -40 "$LOG" >&2 || true
    exit 1
fi
echo "app.cli_scan_during_join.ok=1"

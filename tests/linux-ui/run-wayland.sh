#!/usr/bin/env bash
# Runs the Wayland smoke test under a headless Weston compositor.
# Call inside dbus-run-session.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

OUT="$ROOT/build/linux-ui"
FIX="$ROOT/tests/linux-ui/fixtures"
BIN="$OUT/harness"
if [ "${WHYFY_UI_ASAN:-0}" = "1" ]; then
    BIN="$OUT/harness-asan"
    export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=1}"
    export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}"
fi

if ! command -v weston >/dev/null 2>&1; then
    echo "skip: weston is not installed"
    exit 0
fi

runtime="$(mktemp -d "${TMPDIR:-/tmp}/whyfy-wayland.XXXXXX")"
chmod 700 "$runtime"
export XDG_RUNTIME_DIR="$runtime"
socket="wayland-whyfy-$$"

weston --backend=headless-backend.so --socket="$socket" --idle-time=0 \
    --width=1024 --height=768 >"$OUT/weston.log" 2>&1 &
wpid=$!
cleanup() {
    kill "$wpid" 2>/dev/null || true
    wait "$wpid" 2>/dev/null || true
    rm -rf "$runtime"
}
trap cleanup EXIT

for _ in $(seq 1 50); do
    if [ -S "$runtime/$socket" ]; then
        break
    fi
    sleep 0.1
done
if [ ! -S "$runtime/$socket" ]; then
    echo "error: headless weston did not start" >&2
    cat "$OUT/weston.log" >&2
    exit 1
fi

echo "== headless Wayland (Weston) =="
WAYLAND_DISPLAY="$socket" GDK_BACKEND=wayland "$BIN" wayland "$FIX" | tee "$OUT/wayland.log"

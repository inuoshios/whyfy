#!/usr/bin/env bash
# Runs the Linux UI snapshot/behaviour/fuzz tests under Xvfb and a private
# session bus (invoke via: dbus-run-session -- xvfb-run -a bash run.sh).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

OUT="$ROOT/build/linux-ui"
SHOTS="$OUT/screenshots"
FIX="$ROOT/tests/linux-ui/fixtures"
BIN="$OUT/harness"
SNAP="$OUT/snap"

if [ "${WHYFY_UI_ASAN:-0}" = "1" ]; then
    BIN="$OUT/harness-asan"
    SNAP="$OUT/snap-asan"
    export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=1}"
    export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}"
fi

mkdir -p "$SHOTS"
rm -f "$SHOTS"/*.png

echo "== rendering fixed states (light + dark, 2x) =="
for f in "$FIX"/*.json; do
    name="$(basename "$f" .json)"
    for theme in light dark; do
        "$SNAP" "$f" "$SHOTS/${name}-${theme}.png" "$theme" 2 40
    done
done

echo "== real Xvfb window (1x and GDK_SCALE=2 HiDPI) =="
"$BIN" window-png "$SHOTS/window-xvfb-light.png"
GDK_SCALE=2 "$BIN" window-png "$SHOTS/window-xvfb-hidpi.png"

python3 tests/linux-ui/check_pngs.py "$SHOTS" "$FIX" "$ROOT/docs"

echo "== behaviour, tray, fallback, second instance, idle CPU, fuzz =="
for mode in behavior menu no-host no-tray no-bus grace second-instance retry retry-timeout limits idle fuzz; do
    echo "--- $mode ---"
    "$BIN" "$mode" "$FIX" | tee "$OUT/${mode}.log"
done

echo "== no display =="
set +e
env -u DISPLAY -u WAYLAND_DISPLAY "$BIN" app-init-no-display "$FIX" \
    >"$OUT/no-display.out" 2>"$OUT/no-display.err"
rc=$?
set -e
if [ "$rc" -eq 0 ]; then
    echo "error: app_init succeeded without a display" >&2
    exit 1
fi
if ! grep -q "Whyfy: cannot open a display" "$OUT/no-display.err"; then
    echo "error: missing clear no-display message" >&2
    cat "$OUT/no-display.err" >&2
    exit 1
fi
echo "ok: no display exits $rc with: $(head -n 1 "$OUT/no-display.err")"

if [ "${WHYFY_UI_ASAN:-0}" = "1" ]; then
    echo "PASS linux-ui (AddressSanitizer + UndefinedBehaviorSanitizer)"
else
    echo "PASS linux-ui"
fi

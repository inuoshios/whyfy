#!/usr/bin/env bash
# Builds the Linux UI test tools (snapshot renderer + behaviour harness).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

OUT="$ROOT/build/linux-ui"
mkdir -p "$OUT"

CC="${CC:-cc}"
GTK_CFLAGS="$(pkg-config --cflags gtk+-3.0)"
GTK_LIBS="$(pkg-config --libs gtk+-3.0)"
SRC=(native/linux/ui.c native/linux/ui_json.c native/linux/ui_draw.c native/linux/ui_sni.c)

build_pair() {
    local suffix="$1"
    shift
    local opt=("$@")
    # shellcheck disable=SC2086
    "$CC" -std=c11 -Wall -Wextra "${opt[@]}" -DWF_UI_DEBUG_HOOKS -Inative/linux \
        $GTK_CFLAGS tests/linux-ui/snap.c "${SRC[@]}" $GTK_LIBS -lm \
        -o "$OUT/snap${suffix}"
    # shellcheck disable=SC2086
    "$CC" -std=c11 -Wall -Wextra "${opt[@]}" -DWF_UI_DEBUG_HOOKS -Inative/linux \
        $GTK_CFLAGS tests/linux-ui/harness.c "${SRC[@]}" $GTK_LIBS -lm \
        -o "$OUT/harness${suffix}"
}

build_pair "" -O2

if [ "${WHYFY_UI_ASAN:-0}" = "1" ]; then
    build_pair "-asan" -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
fi

echo "built Linux UI test tools in build/linux-ui"

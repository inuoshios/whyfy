#!/usr/bin/env python3
"""Checks the rendered screenshots exist, decode, and match the macOS layout size."""
import os
import struct
import sys


def png_size(path):
    with open(path, "rb") as f:
        data = f.read(24)
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise SystemExit(f"not a PNG: {path}")
    return struct.unpack(">II", data[16:24])


def main():
    shots = sys.argv[1]
    fixtures = sys.argv[2]
    docs = sys.argv[3]
    names = sorted(
        os.path.splitext(n)[0]
        for n in os.listdir(fixtures)
        if n.endswith(".json")
    )
    assert names, "no fixtures"
    for name in names:
        for theme in ("light", "dark"):
            path = os.path.join(shots, f"{name}-{theme}.png")
            assert os.path.getsize(path) > 2000, f"tiny screenshot {path}"
            w, h = png_size(path)
            assert w > 0 and h > 0, f"bad size {path}"
    live_light = os.path.join(shots, "live-light.png")
    live_dark = os.path.join(shots, "live-dark.png")
    assert open(live_light, "rb").read() != open(live_dark, "rb").read(), \
        "light and dark renderings are identical"
    # The canonical live model has the same logical panel geometry as the macOS
    # doc screenshots (356x490 panel, 40 margin, 2x scale => 872x1140).
    docs_light = os.path.join(docs, "popover-light.png")
    docs_dark = os.path.join(docs, "popover-dark.png")
    if os.path.exists(docs_light):
        assert png_size(live_light) == png_size(docs_light), \
            f"live-light size {png_size(live_light)} != macOS {png_size(docs_light)}"
    if os.path.exists(docs_dark):
        assert png_size(live_dark) == png_size(docs_dark), \
            f"live-dark size {png_size(live_dark)} != macOS {png_size(docs_dark)}"
    assert png_size(os.path.join(shots, "window-xvfb-light.png")) == (356, 490)
    assert png_size(os.path.join(shots, "window-xvfb-hidpi.png")) == (712, 980)
    print(f"checked {len(names) * 2} state screenshots + 2 window screenshots")


if __name__ == "__main__":
    main()

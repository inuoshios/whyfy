#!/usr/bin/env python3
"""Validate the CI result gate from the needs context JSON."""

from __future__ import annotations

import json
import os
import sys


def check_needs(needs) -> list[str]:
    errors = []
    if not isinstance(needs, dict):
        return ["needs context is not an object"]

    detect = needs.get("detect")
    if not isinstance(detect, dict) or detect.get("result") != "success":
        errors.append("detection job did not succeed")
    outputs = detect.get("outputs") if isinstance(detect, dict) else None
    docs_only = outputs.get("docs_only") if isinstance(outputs, dict) else None
    if docs_only not in ("true", "false"):
        errors.append("detection job did not report docs_only=true or false")

    heavy_jobs = [job for job in needs if job != "detect"]
    if not heavy_jobs:
        errors.append("no heavy jobs found in needs context")

    if docs_only in ("true", "false"):
        expected = "skipped" if docs_only == "true" else "success"
        for job in heavy_jobs:
            entry = needs.get(job)
            result = entry.get("result") if isinstance(entry, dict) else None
            if result != expected:
                errors.append(
                    f"{job}: expected {expected} for docs_only={docs_only}, got {result}"
                )
    return errors


def main() -> int:
    try:
        needs = json.loads(os.environ.get("NEEDS_JSON", ""))
    except Exception as exc:
        print(f"CI result: invalid needs context: {exc}", file=sys.stderr)
        return 1
    errors = check_needs(needs)
    if errors:
        for error in errors:
            print(f"CI result: {error}", file=sys.stderr)
        return 1
    detect = needs["detect"]
    print(
        "CI result: passed (docs_only="
        + detect["outputs"]["docs_only"]
        + ")"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())

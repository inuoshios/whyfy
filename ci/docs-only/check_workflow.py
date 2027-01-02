#!/usr/bin/env python3
"""Fail if any job in ci.yml is missing from the CI result job's needs."""

from __future__ import annotations

import re
import sys


def parse_jobs(text: str):
    jobs = {}
    in_jobs = False
    current = None
    for lineno, line in enumerate(text.splitlines(), 1):
        if not in_jobs:
            if re.fullmatch(r"jobs:\s*(?:#.*)?", line):
                in_jobs = True
            continue
        if line and not line.startswith((" ", "\t")):
            break
        match = re.fullmatch(r"  ([A-Za-z0-9_.-]+):\s*(?:#.*)?", line)
        if match:
            current = match.group(1)
            jobs[current] = []
            continue
        if current is not None:
            jobs[current].append((lineno, line))
    return jobs


def parse_needs(block):
    needs = []
    found = False
    index = 0
    while index < len(block):
        lineno, line = block[index]
        match = re.fullmatch(r"    needs:\s*(.*?)\s*(?:#.*)?", line)
        if not match:
            index += 1
            continue
        found = True
        value = match.group(1)
        if value.startswith("["):
            if not value.endswith("]"):
                raise ValueError(f"line {lineno}: unterminated needs list")
            for item in value[1:-1].split(","):
                item = item.strip().strip("'\"")
                if item:
                    needs.append(item)
            index += 1
            continue
        if value:
            needs.append(value.strip("'\""))
            index += 1
            continue
        index += 1
        while index < len(block):
            sub_lineno, sub = block[index]
            item = re.fullmatch(r"\s+-\s+([A-Za-z0-9_.-]+)\s*(?:#.*)?", sub)
            if item:
                needs.append(item.group(1))
                index += 1
            elif not sub.strip() or sub.lstrip().startswith("#"):
                index += 1
            else:
                break
    if not found:
        raise ValueError("CI result job has no needs")
    return needs


def check_workflow(text: str) -> list[str]:
    jobs = parse_jobs(text)
    errors = []
    if "ci-result" not in jobs:
        return ["missing ci-result job"]
    try:
        needs = parse_needs(jobs["ci-result"])
    except ValueError as exc:
        return [str(exc)]
    others = [job for job in jobs if job != "ci-result"]
    missing = [job for job in others if job not in needs]
    if missing:
        errors.append("jobs missing from CI result needs: " + ", ".join(missing))
    unknown = [job for job in needs if job not in jobs]
    if unknown:
        errors.append("CI result needs unknown jobs: " + ", ".join(sorted(set(unknown))))
    if len(needs) != len(set(needs)):
        errors.append("CI result needs contains duplicate jobs")
    return errors


def main() -> int:
    path = sys.argv[1] if len(sys.argv) > 1 else ".github/workflows/ci.yml"
    with open(path, encoding="utf-8") as handle:
        errors = check_workflow(handle.read())
    if errors:
        for error in errors:
            print(f"workflow check: {error}", file=sys.stderr)
        return 1
    print("workflow check: CI result needs every job")
    return 0


if __name__ == "__main__":
    sys.exit(main())

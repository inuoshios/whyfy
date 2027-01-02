#!/usr/bin/env python3
"""Validate that CI result covers every job and always reports a result."""

from __future__ import annotations

import re
import sys

JOB_LINE = re.compile(
    r"""^  (?:"([^"]+)"|'([^']+)'|([A-Za-z0-9_.-]+)):\s*(?:#.*)?$"""
)
NEEDS_ITEM = re.compile(
    r"""\s+-\s+(?:"([^"]+)"|'([^']+)'|([A-Za-z0-9_.-]+))\s*(?:#.*)?$"""
)


def _matched_id(match) -> str:
    return next(group for group in match.groups() if group is not None)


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
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        if line.startswith("  ") and not line.startswith("   "):
            match = JOB_LINE.fullmatch(line)
            if not match:
                raise ValueError(f"line {lineno}: cannot parse job line")
            job = _matched_id(match)
            if job in jobs:
                raise ValueError(f"line {lineno}: duplicate job id {job}")
            current = job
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
            _, sub = block[index]
            item = NEEDS_ITEM.fullmatch(sub)
            if item:
                needs.append(_matched_id(item))
                index += 1
            elif not sub.strip() or sub.lstrip().startswith("#"):
                index += 1
            else:
                break
    if not found:
        raise ValueError("CI result job has no needs")
    return needs


def _is_always(value: str) -> bool:
    value = value.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
        value = value[1:-1].strip()
    if value.startswith("${{") and value.endswith("}}"):
        value = value[3:-2].strip()
    return value == "always()"


def has_always_if(block) -> bool:
    conditions = []
    for _, line in block:
        match = re.fullmatch(r"    if:\s*(.*?)\s*(?:#.*)?", line)
        if match:
            conditions.append(match.group(1))
    return len(conditions) == 1 and _is_always(conditions[0])


def check_workflow(text: str) -> list[str]:
    try:
        jobs = parse_jobs(text)
    except ValueError as exc:
        return [str(exc)]
    errors = []
    if "ci-result" not in jobs:
        return ["missing ci-result job"]
    result_block = jobs["ci-result"]
    if not has_always_if(result_block):
        errors.append("CI result job lacks if: always()")
    try:
        needs = parse_needs(result_block)
    except ValueError as exc:
        return errors + [str(exc)]
    others = [job for job in jobs if job != "ci-result"]
    missing = [job for job in others if job not in needs]
    if missing:
        errors.append("jobs missing from CI result needs: " + ", ".join(missing))
    unknown = [job for job in needs if job not in jobs]
    if unknown:
        errors.append(
            "CI result needs unknown jobs: " + ", ".join(sorted(set(unknown)))
        )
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
    print("workflow check: CI result needs every job and has if: always()")
    return 0


if __name__ == "__main__":
    sys.exit(main())

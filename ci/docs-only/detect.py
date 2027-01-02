#!/usr/bin/env python3
"""Report whether a GitHub event changed documentation files only.

The allow-list is intentionally small and explicit. Anything unknown, empty,
deleted, renamed, or failed reports docs_only=false so the full CI still runs.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys

DOC_FILES = frozenset({b"README.md", b"INSTALL.md", b".github/CODEOWNERS"})
DOC_PREFIX = b"docs/"
SHA_RE = re.compile(rb"[0-9a-fA-F]{40,64}")
ZERO_RE = re.compile(rb"0+")


class GitError(Exception):
    pass


def is_docs_path(path: bytes) -> bool:
    if not path:
        return False
    parts = path.split(b"/")
    if any(part in (b"", b".", b"..") for part in parts):
        return False
    if path in DOC_FILES:
        return True
    return len(parts) > 1 and parts[0] == b"docs"


def parse_name_status(output: bytes):
    fields = output.split(b"\0")
    if fields and fields[-1] == b"":
        fields.pop()
    entries = []
    index = 0
    while index < len(fields):
        status = fields[index]
        index += 1
        if not status:
            raise ValueError("empty status")
        kind = status[:1]
        if kind in (b"R", b"C"):
            if index + 2 > len(fields):
                raise ValueError("truncated rename or copy entry")
            old, new = fields[index], fields[index + 1]
            index += 2
            entries.append((kind, old, new))
        else:
            if index + 1 > len(fields):
                raise ValueError("truncated entry")
            entries.append((kind, fields[index]))
            index += 1
    return entries


def docs_only_from_diff(output: bytes) -> bool:
    entries = parse_name_status(output)
    if not entries:
        return False
    for entry in entries:
        kind = entry[0]
        if kind not in (b"A", b"M"):
            return False
        if not is_docs_path(entry[1]):
            return False
    return True


def _git(args, cwd=None) -> bytes:
    proc = subprocess.run(
        ["git", *args],
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if proc.returncode != 0:
        raise GitError(f"git {args[0]} failed")
    return proc.stdout


def _valid_sha(raw: str) -> bytes:
    value = raw.encode("utf-8", "surrogateescape")
    if not SHA_RE.fullmatch(value):
        return b""
    return value


def _commit_exists(sha: bytes, cwd=None) -> bool:
    try:
        _git(["cat-file", "-e", sha.decode("ascii") + "^{commit}"], cwd)
    except GitError:
        return False
    return True


def _diff_name_status(base: str, head: str, cwd=None) -> bytes:
    return _git(
        [
            "diff",
            "--name-status",
            "-z",
            "-M",
            "-C",
            "--find-copies-harder",
            "--no-ext-diff",
            base,
            head,
        ],
        cwd,
    )


def _merge_base(base: bytes, head: bytes, cwd=None) -> bytes:
    output = _git(
        ["merge-base", "--all", base.decode("ascii"), head.decode("ascii")], cwd
    )
    bases = output.split()
    if len(bases) != 1 or not SHA_RE.fullmatch(bases[0]):
        return b""
    return bases[0]


def detect_docs_only(
    event_name: str,
    pr_base_sha: str,
    pr_head_sha: str,
    push_before_sha: str,
    push_after_sha: str,
    cwd=None,
    merge_sha: str = "",
) -> bool:
    try:
        if event_name == "pull_request":
            base = _valid_sha(pr_base_sha)
            head = _valid_sha(pr_head_sha)
            landing = _valid_sha(merge_sha)
            if not base or not head or not landing:
                return False
            if (
                not _commit_exists(base, cwd)
                or not _commit_exists(head, cwd)
                or not _commit_exists(landing, cwd)
            ):
                return False
            merge_base = _merge_base(base, head, cwd)
            if not merge_base:
                return False
            if not docs_only_from_diff(
                _diff_name_status(
                    merge_base.decode("ascii"), head.decode("ascii"), cwd
                )
            ):
                return False
            first_parent = _git(
                ["rev-parse", "--verify", landing.decode("ascii") + "^1"], cwd
            ).strip()
            if first_parent != base:
                return False
            return docs_only_from_diff(
                _diff_name_status(base.decode("ascii"), landing.decode("ascii"), cwd)
            )
        if event_name == "push":
            before = _valid_sha(push_before_sha)
            after = _valid_sha(push_after_sha)
            if not before or not after:
                return False
            if ZERO_RE.fullmatch(before) or ZERO_RE.fullmatch(after):
                return False
            if not _commit_exists(before, cwd) or not _commit_exists(after, cwd):
                return False
            output = _diff_name_status(
                before.decode("ascii"), after.decode("ascii"), cwd
            )
            return docs_only_from_diff(output)
        return False
    except Exception:
        return False


def main() -> int:
    docs_only = detect_docs_only(
        os.environ.get("EVENT_NAME", ""),
        os.environ.get("PR_BASE_SHA", ""),
        os.environ.get("PR_HEAD_SHA", ""),
        os.environ.get("PUSH_BEFORE_SHA", ""),
        os.environ.get("PUSH_AFTER_SHA", ""),
        merge_sha=os.environ.get("MERGE_SHA", ""),
    )
    print("docs_only=true" if docs_only else "docs_only=false")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Check README translations against the English README.

Compares every docs/readme/README.<locale>.md with README.md:
- same number and levels of headings in order
- same code blocks, with comments ignored
- same table row counts
- every relative link and image exists
- every in-page anchor resolves
- same set of external URLs

Usage: scripts/check-readme-translations.py [translation.md ...]
With no arguments, checks all six committed translations.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parent.parent
REFERENCE = ROOT / "README.md"
TRANSLATIONS = [
    ROOT / "docs/readme/README.zh-CN.md",
    ROOT / "docs/readme/README.es.md",
    ROOT / "docs/readme/README.fr.md",
    ROOT / "docs/readme/README.pt-BR.md",
    ROOT / "docs/readme/README.de.md",
    ROOT / "docs/readme/README.ja.md",
]

FENCE_OPEN = re.compile(r"^\s*```(\S*)\s*$")
FENCE_CLOSE = re.compile(r"^\s*```\s*$")
HEADING = re.compile(r"^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$")
TABLE_ROW = re.compile(r"^\s*\|")
INLINE_LINK = re.compile(
    r"!?\[[^\]]*\]\(\s*(<[^>]+>|[^)\s]+)(?:\s+[\"'][^\"']*[\"'])?\s*\)"
)
HTML_ATTR = re.compile(
    r"\b(?:src|href)\s*=\s*(?:\"([^\"]*)\"|'([^']*)')", re.IGNORECASE
)
HTML_SRCSET = re.compile(
    r"\bsrcset\s*=\s*(?:\"([^\"]*)\"|'([^']*)')", re.IGNORECASE
)
AUTOLINK = re.compile(r"<(https?://[^>\s]+)>")
HTTP = re.compile(r"^https?://", re.IGNORECASE)


def parse_markdown(path: Path):
    """Return headings, code blocks, table row counts and link targets."""
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()

    headings: list[tuple[int, str]] = []
    code_blocks: list[tuple[str, list[str]]] = []
    tables: list[int] = []

    outside: list[str] = []
    i = 0
    in_table = False
    table_rows = 0

    while i < len(lines):
        line = lines[i]
        open_match = FENCE_OPEN.match(line)
        if open_match and not line.strip().startswith("````"):
            lang = open_match.group(1)
            body: list[str] = []
            i += 1
            while i < len(lines) and not FENCE_CLOSE.match(lines[i]):
                body.append(lines[i])
                i += 1
            if i >= len(lines):
                raise ValueError(f"{path}: unclosed code fence at line {i}")
            code_blocks.append((lang, strip_comments(body, lang)))
            i += 1
            if in_table:
                tables.append(table_rows)
                in_table = False
                table_rows = 0
            continue

        if TABLE_ROW.match(line):
            if not in_table:
                in_table = True
                table_rows = 0
            table_rows += 1
            i += 1
            continue
        if in_table:
            tables.append(table_rows)
            in_table = False
            table_rows = 0

        heading_match = HEADING.match(line)
        if heading_match:
            headings.append((len(heading_match.group(1)), heading_match.group(2)))
        outside.append(line)
        i += 1

    if in_table:
        tables.append(table_rows)

    # Links are extracted from prose outside fenced code blocks.
    prose = "\n".join(outside)
    destinations: list[str] = []
    for match in INLINE_LINK.finditer(prose):
        dest = match.group(1)
        if dest.startswith("<") and dest.endswith(">"):
            dest = dest[1:-1]
        destinations.append(dest)
    for pattern in (HTML_ATTR, HTML_SRCSET):
        for match in pattern.finditer(prose):
            value = match.group(1) if match.group(1) is not None else match.group(2)
            if pattern is HTML_SRCSET:
                for candidate in value.split(","):
                    parts = candidate.strip().split()
                    if parts:
                        destinations.append(parts[0])
            else:
                destinations.append(value)
    for match in AUTOLINK.finditer(prose):
        destinations.append(match.group(1))

    return headings, code_blocks, tables, destinations


def strip_comments(lines: list[str], lang: str) -> list[str]:
    """Drop comments and blank lines so only executable/content lines remain."""
    cleaned: list[str] = []
    hash_comments = lang not in {"json"}
    for line in lines:
        if hash_comments:
            if re.match(r"^\s*#", line):
                continue
            line = re.sub(r"\s+#.*$", "", line).rstrip()
        else:
            line = line.rstrip()
        if line.strip():
            cleaned.append(line)
    return cleaned


def heading_plain_text(text: str) -> str:
    """Strip inline markdown from a heading before making its anchor."""
    text = re.sub(r"!\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"<[^>]+>", "", text)
    text = text.replace("`", "")
    text = re.sub(r"[\*_~]", "", text)
    return text.strip()


def github_slug(text: str) -> str:
    """Approximate GitHub's heading anchor slugger."""
    text = heading_plain_text(text).lower()
    text = re.sub(r"[^\w\s-]", "", text, flags=re.UNICODE)
    text = re.sub(r"\s", "-", text)
    return text


def anchors_for(headings: list[tuple[int, str]]) -> set[str]:
    seen: dict[str, int] = {}
    anchors: set[str] = set()
    for _, text in headings:
        slug = github_slug(text)
        count = seen.get(slug, 0)
        seen[slug] = count + 1
        anchor = slug if count == 0 else f"{slug}-{count}"
        anchors.add(anchor)
    return anchors


def check(label: str, reference: Path, translation: Path) -> list[str]:
    errors: list[str] = []
    ref_headings, ref_blocks, ref_tables, ref_links = parse_markdown(reference)
    headings, blocks, tables, links = parse_markdown(translation)

    if len(headings) != len(ref_headings):
        errors.append(
            f"heading count: {len(headings)} != {len(ref_headings)} in README.md"
        )
    for index, (got, want) in enumerate(zip(headings, ref_headings), start=1):
        if got[0] != want[0]:
            errors.append(
                f"heading {index}: level {got[0]} != level {want[0]} "
                f"({got[1]!r} vs {want[1]!r})"
            )

    if len(blocks) != len(ref_blocks):
        errors.append(
            f"code block count: {len(blocks)} != {len(ref_blocks)} in README.md"
        )
    for index, (got, want) in enumerate(zip(blocks, ref_blocks), start=1):
        if got != want:
            if got[0] != want[0]:
                errors.append(
                    f"code block {index}: language {got[0]!r} != {want[0]!r}"
                )
            else:
                got_lines, want_lines = got[1], want[1]
                detail = "content differs"
                for line_index, (a, b) in enumerate(
                    zip(got_lines, want_lines), start=1
                ):
                    if a != b:
                        detail = f"line {line_index}: {a!r} != {b!r}"
                        break
                else:
                    detail = (
                        f"line count {len(got_lines)} != {len(want_lines)}"
                    )
                errors.append(f"code block {index}: {detail}")

    if tables != ref_tables:
        errors.append(f"table row counts: {tables} != {ref_tables} in README.md")

    anchors = anchors_for(headings)
    external_ref = {link for link in ref_links if HTTP.match(link)}
    external = {link for link in links if HTTP.match(link)}
    missing_urls = sorted(external_ref - external)
    extra_urls = sorted(external - external_ref)
    if missing_urls:
        errors.append(f"missing external URLs: {missing_urls}")
    if extra_urls:
        errors.append(f"extra external URLs: {extra_urls}")

    base = translation.parent
    for dest in links:
        if HTTP.match(dest) or dest.startswith("mailto:"):
            continue
        if dest.startswith("#"):
            anchor = unquote(dest[1:])
            if anchor not in anchors:
                errors.append(f"unresolved in-page anchor: {dest}")
            continue
        target = dest.split("#", 1)[0].split("?", 1)[0]
        if not target:
            continue
        resolved = (base / unquote(target)).resolve()
        if not resolved.exists():
            errors.append(f"relative link target does not exist: {dest}")

    return errors


def main(argv: list[str]) -> int:
    paths = [Path(arg) for arg in argv] if argv else TRANSLATIONS
    failed = False
    for path in paths:
        if not path.is_absolute():
            path = (Path.cwd() / path).resolve()
        if not path.exists():
            print(f"FAIL {path}: file not found")
            failed = True
            continue
        try:
            errors = check(path.name, REFERENCE, path)
        except ValueError as exc:
            print(f"FAIL {path}: {exc}")
            failed = True
            continue
        if errors:
            failed = True
            print(f"FAIL {path.relative_to(ROOT) if path.is_relative_to(ROOT) else path}")
            for error in errors:
                print(f"  - {error}")
        else:
            print(
                f"OK   {path.relative_to(ROOT) if path.is_relative_to(ROOT) else path}"
            )
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

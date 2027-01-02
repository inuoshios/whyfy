#!/usr/bin/env python3
"""Check README translations against the English README.

Compares every docs/readme/README.<locale>.md with README.md:
- same number and levels of headings in order
- same code blocks, with comments ignored
- same table row counts and the same inline code in each table row
  (inline-code order within a row is ignored, since grammar may reorder clauses)
- link and image targets in order: language-switcher links, relative targets
  resolved to the same file, and in-page anchors mapped to the heading at the
  same position
- every relative link and image exists and every in-page anchor resolves,
  including anchors on relative Markdown links
- the same external URLs with the same counts (bare URLs included)

Prose and heading text (including prose in table cells) are left to human
review. Numbers per section are not compared: translations legitimately add
digits for spelled-out English numbers or repeat numbers in bracketed glosses,
which causes false alarms. Code comments in fenced blocks are ignored by design.

Usage: scripts/check-readme-translations.py [translation.md ...]
With no arguments, checks all six committed translations.
"""

from __future__ import annotations

import re
import sys
from collections import Counter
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
NAV_FILES = {
    "English": "README.md",
    "简体中文": "docs/readme/README.zh-CN.md",
    "Español": "docs/readme/README.es.md",
    "Français": "docs/readme/README.fr.md",
    "Português (Brasil)": "docs/readme/README.pt-BR.md",
    "Deutsch": "docs/readme/README.de.md",
    "日本語": "docs/readme/README.ja.md",
}

FENCE_OPEN = re.compile(r"^\s*```(\S*)\s*$")
FENCE_CLOSE = re.compile(r"^\s*```\s*$")
HEADING = re.compile(r"^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$")
TABLE_ROW = re.compile(r"^\s*\|")
INLINE_LINK = re.compile(
    r"(!?)\[[^\]]*\]\(\s*(<[^>]+>|[^)\s]+)(?:\s+[\"'][^\"']*[\"'])?\s*\)"
)
HTML_TAG = re.compile(r"<(img|source|a)\b[^>]*>", re.IGNORECASE)
HTML_ATTR = re.compile(
    r"\b(src|href|srcset)\s*=\s*(?:\"([^\"]*)\"|'([^']*)')", re.IGNORECASE
)
AUTOLINK = re.compile(r"<(https?://[^>\s]+)>")
BARE_URL = re.compile(r"https?://[^\s<>()\[\]\"'`]+", re.IGNORECASE)
HTTP = re.compile(r"^https?://", re.IGNORECASE)
NAV_LINK = re.compile(r"\[([^\]]+)\]\(([^)\s]+)\)")
NAV_PLAIN = re.compile(r"[^\[\]]+")
CODE_SPAN = re.compile(r"`([^`]*)`")


def display_path(path: Path) -> str:
    try:
        return path.relative_to(ROOT).as_posix()
    except ValueError:
        return path.as_posix()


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


def anchor_map(headings: list[tuple[int, str]]) -> dict[str, int]:
    """Map each GitHub anchor to the 0-based position of its heading."""
    seen: dict[str, int] = {}
    mapping: dict[str, int] = {}
    for index, (_level, text) in enumerate(headings):
        slug = github_slug(text)
        count = seen.get(slug, 0)
        seen[slug] = count + 1
        key = slug if count == 0 else f"{slug}-{count}"
        mapping[key] = index
    return mapping


def read_anchors(path: Path, cache: dict[Path, dict[str, int]]) -> dict[str, int]:
    if path not in cache:
        headings: list[tuple[int, str]] = []
        in_code = False
        for line in path.read_text(encoding="utf-8").splitlines():
            if FENCE_OPEN.match(line) or FENCE_CLOSE.match(line):
                in_code = not in_code
                continue
            if in_code:
                continue
            match = HEADING.match(line)
            if match:
                headings.append((len(match.group(1)), match.group(2)))
        cache[path] = anchor_map(headings)
    return cache[path]


def parse_nav_line(
    text: str, path: Path, errors: list[str], tokens: list[tuple[int, str, str, str]]
) -> bool:
    parts = [part.strip() for part in text.split("|")]
    if len(parts) != len(NAV_FILES):
        return False
    parsed: list[tuple[str, str | None]] = []
    for part in parts:
        match = NAV_LINK.fullmatch(part)
        if match:
            parsed.append((match.group(1).strip(), match.group(2)))
            continue
        match = NAV_PLAIN.fullmatch(part)
        if match:
            parsed.append((match.group(0).strip(), None))
            continue
        return False
    labels = [label for label, _ in parsed]
    if labels != list(NAV_FILES):
        return False

    base = path.parent
    current = path.resolve()
    for label, dest in parsed:
        expected = (ROOT / NAV_FILES[label]).resolve()
        if dest is None:
            if expected != current:
                errors.append(
                    f"language switcher leaves {label} unlinked, "
                    f"but this file is {display_path(current)}"
                )
        else:
            if HTTP.match(dest) or dest.startswith("#"):
                errors.append(
                    f"language switcher link for {label} is not a relative "
                    f"README link: {dest}"
                )
            else:
                resolved = (base / unquote(dest.split("#", 1)[0])).resolve()
                if resolved != expected:
                    errors.append(
                        f"language switcher link for {label} resolves to "
                        f"{display_path(resolved)}, expected {display_path(expected)}"
                    )
        tokens.append((0, "nav", f"nav:{display_path(expected)}", "|"))
    return True


def parse_markdown(path: Path):
    """Return headings, code blocks, tables, link tokens, URLs and errors."""
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()

    headings: list[tuple[int, str]] = []
    code_blocks: list[tuple[str, list[str]]] = []
    prose_lines: list[tuple[int, str]] = []

    i = 0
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
            continue
        prose_lines.append((i + 1, line))
        i += 1

    tables: list[list[tuple[str, ...]]] = []
    in_table = False
    table_rows: list[tuple[str, ...]] = []
    last_table_line = -2

    for line_no, line in prose_lines:
        heading_match = HEADING.match(line)
        if heading_match:
            headings.append((len(heading_match.group(1)), heading_match.group(2)))
        if TABLE_ROW.match(line):
            if not in_table or line_no != last_table_line + 1:
                if in_table:
                    tables.append(table_rows)
                in_table = True
                table_rows = []
            table_rows.append(tuple(sorted(CODE_SPAN.findall(line))))
            last_table_line = line_no
        elif in_table:
            tables.append(table_rows)
            in_table = False
            table_rows = []
    if in_table:
        tables.append(table_rows)

    errors: list[str] = []
    anchors = anchor_map(headings)
    tokens: list[tuple[int, str, str, str]] = []
    external: Counter[str] = Counter()
    anchor_cache: dict[Path, dict[str, int]] = {path.resolve(): anchors}
    base = path.parent
    nav_seen = False

    for line_no, line in prose_lines:
        for match in BARE_URL.finditer(line):
            url = match.group(0).rstrip(".,;:!?。，、；：")
            external[url] += 1

        if parse_nav_line(line, path, errors, tokens):
            nav_seen = True
            continue
        if not line.strip():
            continue

        candidates: list[tuple[int, str, str, str]] = []
        for match in INLINE_LINK.finditer(line):
            dest = match.group(2)
            if dest.startswith("<") and dest.endswith(">"):
                dest = dest[1:-1]
            kind = "image" if match.group(1) == "!" else "link"
            candidates.append((match.start(), kind, dest, match.group(0)))
        for tag_match in HTML_TAG.finditer(line):
            tag = tag_match.group(1).lower()
            kind = "image" if tag in {"img", "source"} else "link"
            for attr_match in HTML_ATTR.finditer(tag_match.group(0)):
                attr = attr_match.group(1).lower()
                value = (
                    attr_match.group(2)
                    if attr_match.group(2) is not None
                    else attr_match.group(3)
                )
                if attr == "srcset":
                    for candidate in value.split(","):
                        parts = candidate.strip().split()
                        if parts:
                            candidates.append(
                                (
                                    tag_match.start() + attr_match.start(),
                                    kind,
                                    parts[0],
                                    attr_match.group(0),
                                )
                            )
                else:
                    candidates.append(
                        (
                            tag_match.start() + attr_match.start(),
                            kind,
                            value,
                            attr_match.group(0),
                        )
                    )
        for match in AUTOLINK.finditer(line):
            candidates.append((match.start(), "link", match.group(1), match.group(0)))
        candidates.sort(key=lambda item: item[0])

        for _pos, kind, dest, raw in candidates:
            if HTTP.match(dest):
                tokens.append((line_no, kind, f"ext:{dest}", raw))
            elif dest.startswith("mailto:"):
                tokens.append((line_no, kind, f"other:{dest}", raw))
            elif dest.startswith("#"):
                anchor = unquote(dest[1:])
                if anchor not in anchors:
                    errors.append(f"line {line_no}: unresolved in-page anchor: {dest}")
                    tokens.append((line_no, kind, f"bad-anchor:{dest}", raw))
                else:
                    tokens.append((line_no, kind, f"anchor:{anchors[anchor]}", raw))
            else:
                target, _, fragment = dest.partition("#")
                target = target.split("?", 1)[0]
                if not target:
                    errors.append(f"line {line_no}: empty relative link: {dest}")
                    tokens.append((line_no, kind, f"bad-link:{dest}", raw))
                    continue
                resolved = (base / unquote(target)).resolve()
                if not resolved.exists():
                    errors.append(
                        f"line {line_no}: relative link target does not exist: {dest}"
                    )
                    tokens.append((line_no, kind, f"missing:{dest}", raw))
                    continue
                if fragment:
                    fragment = unquote(fragment)
                    if resolved.suffix.lower() == ".md":
                        target_anchors = read_anchors(resolved, anchor_cache)
                        if fragment not in target_anchors:
                            errors.append(
                                f"line {line_no}: unresolved anchor on relative "
                                f"link: {dest}"
                            )
                    else:
                        errors.append(
                            f"line {line_no}: fragment on non-Markdown relative "
                            f"link: {dest}"
                        )
                tokens.append(
                    (line_no, kind, f"rel:{display_path(resolved)}", raw)
                )

    if not nav_seen:
        errors.append("missing or malformed language switcher line")

    return headings, code_blocks, tables, tokens, external, errors


def check(label: str, reference: Path, translation: Path) -> list[str]:
    errors: list[str] = []
    (
        ref_headings,
        ref_blocks,
        ref_tables,
        ref_tokens,
        ref_external,
        ref_errors,
    ) = parse_markdown(reference)
    (
        headings,
        blocks,
        tables,
        tokens,
        external,
        own_errors,
    ) = parse_markdown(translation)
    errors.extend(own_errors)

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
                    detail = f"line count {len(got_lines)} != {len(want_lines)}"
                errors.append(f"code block {index}: {detail}")

    ref_table_counts = [len(table) for table in ref_tables]
    table_counts = [len(table) for table in tables]
    if table_counts != ref_table_counts:
        errors.append(
            f"table row counts: {table_counts} != {ref_table_counts} in README.md"
        )
    for table_index, (table, ref_table) in enumerate(
        zip(tables, ref_tables), start=1
    ):
        for row_index, (row, ref_row) in enumerate(
            zip(table, ref_table), start=1
        ):
            if row != ref_row:
                errors.append(
                    f"table {table_index} row {row_index} inline code: "
                    f"{row} != {ref_row}"
                )

    if len(tokens) != len(ref_tokens):
        errors.append(
            f"link/image target count: {len(tokens)} != {len(ref_tokens)} "
            "in README.md"
        )
    for index, (got, want) in enumerate(zip(tokens, ref_tokens), start=1):
        if got[1:3] != want[1:3]:
            errors.append(
                f"link/image target {index} (line {got[0]}): "
                f"{got[1]}:{got[2]} != {want[1]}:{want[2]}, "
                f"expected from README line {want[0]}"
            )

    missing_urls = ref_external - external
    extra_urls = external - ref_external
    if missing_urls or extra_urls:
        missing = ", ".join(f"{url} x{count}" for url, count in sorted(missing_urls.items()))
        extra = ", ".join(f"{url} x{count}" for url, count in sorted(extra_urls.items()))
        parts = []
        if missing:
            parts.append(f"missing: {missing}")
        if extra:
            parts.append(f"extra: {extra}")
        errors.append("external URL counts differ: " + "; ".join(parts))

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
            label = display_path(path) if path.is_relative_to(ROOT) else path
            print(f"FAIL {label}")
            for error in errors:
                print(f"  - {error}")
        else:
            label = display_path(path) if path.is_relative_to(ROOT) else path
            print(f"OK   {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

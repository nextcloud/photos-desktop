#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rewrite "SPEC §n" references of the 2026-11-27 numbering to the current docs/SPEC.md.

The mapping is the table in docs/archive/SPEC-section-map.md (read at run time, the single source). Dry run by default:
prints what would change and the counts. --apply writes the files. Run it ONCE, after the branches written against the
old numbering are merged; a second run would map the new numbers again.

    scripts/renumber-spec-refs.py [--apply] [--verbose] [PATH ...]

Without PATHs it covers src/, tests/, shell/ and .github/workflows/release.yml (the files that still use the old
numbering; the docs, the packaging files, CMakeLists.txt and build.yml were renumbered by hand on 2026-12-03).
"""

import argparse
import re
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAP_FILE = ROOT / "docs" / "archive" / "SPEC-section-map.md"
DEFAULT_PATHS = ["src", "tests", "shell", ".github/workflows/release.yml"]
ARCHIVE_PREFIX = "SPEC-2026-11-27"
TEXT_SUFFIXES = {".cpp", ".h", ".mm", ".qml", ".js", ".txt", ".cmake", ".in", ".yml", ".yaml", ".py", ".ps1", ".sh",
                 ".xml", ".wxs", ".json", ".md", ".desktop", ".ini", ".rc", ".service", ".plist"}

PATH_RENAMES = [
    ("docs/reference/photos-server-api.md", "docs/reference/server/photos-server-api.md"),
    ("docs/reference/photos-extended-api.md", "docs/reference/server/photos-extended-api.md"),
    ("docs/reference/nextcloud-ios-and-nextcloudkit.md", "docs/reference/apple-app/nextcloud-ios-and-nextcloudkit.md"),
    ("docs/reference/apple/", "docs/reference/apple-app/"),
]

NUM = r"\d+(?:\.\d+)*"
SEP = r"(?:,\s*|\s+and\s+|\s+or\s+|\s*;\s*|\s*/\s*)"
RANGE = r"\s*[–-]\s*"
# "SPEC §a", then more references joined by commas, "and", "or", ranges, or "row(s)" (rows of the old parity map).
CHAIN = re.compile(
    rf"\bSPEC §({NUM})((?:(?:{SEP}|{RANGE}|\s+rows?\s+|{SEP}rows?\s+)§{NUM})*)")
PART = re.compile(rf"({SEP}|{RANGE}|\s+rows?\s+|{SEP}rows?\s+)§({NUM})")


def load_map():
    exact, wildcard = {}, {}
    row = re.compile(r"^\|\s*§(\d+(?:\.\d+)*)(\.\*)?\s*\|[^|]*\|\s*([^|]+?)\s*\|")
    for line in MAP_FILE.read_text(encoding="utf-8").splitlines():
        m = row.match(line)
        if not m:
            continue
        old, star, new = m.group(1), m.group(2), m.group(3)
        if new.startswith("§"):
            target = ("new", new[1:])
        elif new == "archive":
            target = ("archive", None)
        elif new == "Apple":
            target = ("apple", None)
        else:
            sys.exit(f"{MAP_FILE}: cannot read the New column of §{old}: {new!r}")
        (wildcard if star else exact)[old] = target
    if not exact:
        sys.exit(f"{MAP_FILE}: no mapping rows found")
    return exact, wildcard


EXACT, WILDCARD = load_map()


def map_one(old):
    """(kind, number) for an old number: kind is new, archive, apple, or None when the table has no row."""
    if old in EXACT:
        kind, new = EXACT[old]
    else:
        top = old.split(".")[0]
        if "." in old and top in WILDCARD:
            kind, new = WILDCARD[top]
        else:
            return None, old
    if kind == "new":
        return "new", new
    return kind, old


def key(number):
    return tuple(int(x) for x in number.split("."))


PREFIX = {"new": "SPEC", "archive": ARCHIVE_PREFIX, "apple": "Apple"}


def rewrite_chain(match, stats, unmapped):
    first = match.group(1)
    rest = match.group(2) or ""
    parts = [("", first)] + [(m.group(1), m.group(2)) for m in PART.finditer(rest)]

    # Map every reference; references after "row(s)" are rows of the old parity map and stay as they are.
    mapped = []
    in_rows = False
    for sep, number in parts:
        if re.search(r"rows?", sep):
            in_rows = True  # the rest of the chain lists rows
        if in_rows:
            mapped.append((sep, "row", number, number))
            stats["row (kept)"] += 1
            continue
        kind, new = map_one(number)
        if kind is None:
            unmapped[number] += 1
            stats["unmappable (kept)"] += 1
            kind, new = "unmapped", number
        else:
            stats[kind] += 1
        mapped.append((sep, kind, number, new))

    # A range must map to an ordered range of the same kind; otherwise it points to the archive.
    for i in range(1, len(mapped)):
        sep, kind, old, new = mapped[i]
        if re.match(rf"^{RANGE}$", sep):
            psep, pkind, pold, pnew = mapped[i - 1]
            if not (kind == pkind == "new" and key(pnew) < key(new)):
                for j in (i - 1, i):
                    s, k, o, n = mapped[j]
                    if k in ("new", "apple"):
                        stats[k] -= 1
                        stats["archive"] += 1
                    mapped[j] = (s, "archive", o, o)

    out = []
    previous = None
    for sep, kind, old, new in mapped:
        if kind == "row":
            out.append(f"{sep}§{new}")
            continue
        shown_kind = "new" if kind == "unmapped" else kind
        if previous is None:
            out.append(f"{PREFIX[shown_kind]} §{new}")
        elif shown_kind != previous:
            out.append(f"{sep}{PREFIX[shown_kind]} §{new}")
        else:
            out.append(f"{sep}§{new}")
        previous = shown_kind
    return "".join(out)


def files_under(paths):
    tracked = subprocess.run(["git", "ls-files", "-z", "--", *paths], cwd=ROOT, capture_output=True, check=True)
    for name in tracked.stdout.decode().split("\0"):
        if not name:
            continue
        path = ROOT / name
        if path.suffix in TEXT_SUFFIXES or path.name == "CMakeLists.txt":
            yield path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="*", help="files or folders (default: %(default)s)", default=DEFAULT_PATHS)
    parser.add_argument("--apply", action="store_true", help="write the changes (default: dry run)")
    parser.add_argument("-v", "--verbose", action="store_true", help="print every changed line")
    args = parser.parse_args()

    stats = Counter()
    unmapped = Counter()
    changed_files = 0
    long_lines = 0
    for path in files_under(args.paths):
        text = path.read_text(encoding="utf-8", errors="surrogateescape")
        new_text = CHAIN.sub(lambda m: rewrite_chain(m, stats, unmapped), text)
        for old, new in PATH_RENAMES:
            count = new_text.count(old)
            if count:
                stats["reference path"] += count
                new_text = new_text.replace(old, new)
        if new_text == text:
            continue
        changed_files += 1
        rel = path.relative_to(ROOT)
        old_lines, new_lines = text.splitlines(), new_text.splitlines()
        for number, (a, b) in enumerate(zip(old_lines, new_lines), 1):
            if a != b:
                if len(b) > 120 >= len(a):
                    long_lines += 1
                if args.verbose:
                    print(f"{rel}:{number}:\n  - {a.strip()}\n  + {b.strip()}")
        if args.apply:
            path.write_text(new_text, encoding="utf-8", errors="surrogateescape")

    refs = sum(v for k, v in stats.items() if k != "reference path")
    print(f"{'Rewrote' if args.apply else 'Would rewrite'} {changed_files} files.")
    print(f"SPEC § references: {refs}")
    print(f"  mapped to a section of SPEC.md: {stats['new']}")
    print(f"  mapped to the Apple spec (cited as SPEC, no section of their own): {stats['apple']}")
    print(f"  pointed to the archived spec ({ARCHIVE_PREFIX}): {stats['archive']}")
    print(f"  rows of the old parity map (kept): {stats['row (kept)']}")
    print(f"  unmappable (no row in the map, kept): {stats['unmappable (kept)']}"
          + (f" — {', '.join('§' + k + ' ×' + str(v) for k, v in sorted(unmapped.items()))}" if unmapped else ""))
    print(f"Reference-doc paths: {stats['reference path']}")
    if long_lines:
        print(f"Note: {long_lines} rewritten lines are now longer than 120 characters.")
    if not args.apply:
        print("Dry run: nothing written (use --apply).")


if __name__ == "__main__":
    main()

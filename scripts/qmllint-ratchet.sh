#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# qmllint as a ratchet (SPEC §12 asks for "qmllint with no warnings"; the tree is not there yet). Runs qmllint over the
# QML modules of a configured and built tree (the `all_qmllint_json` target), counts the warnings per category and
# compares the counts with the checked-in baseline. It fails only when a category has MORE warnings than the baseline
# (or a category appears that the baseline does not have). Fewer warnings pass, with a reminder to lower the baseline.
#
#   scripts/qmllint-ratchet.sh [--build-dir DIR] [--update] [--list CATEGORY]
#
# --build-dir  the build folder (default build/dev-debug). Build the app first: qmllint reads the modules' type
#              information from the build, and counts "import" warnings without it.
# --update     write the counts of this run as the new baseline for this Qt version (after fixing warnings, or to
#              record the first baseline for a Qt version)
# --list       print the warnings of one category (file:line: message), to find what a failing run complains about
#
# One baseline per Qt minor version, scripts/qmllint-baseline/qt-<major>.<minor>.txt, because qmllint finds different
# things from version to version. Without a baseline for the Qt version in use, the run only reports: it prints the
# counts, writes them to <build dir>/qmllint-counts-qt-<major>.<minor>.txt (CI uploads that file; check it in as the
# baseline) and exits 0.
#
# Exit codes: 0 ok or report only, 1 a count went up, 2 qmllint could not be run.

set -uo pipefail

build_dir=build/dev-debug
update=0
list=""
while [ $# -gt 0 ]; do
    case "$1" in
        --build-dir) build_dir="$2"; shift 2 ;;
        --update) update=1; shift ;;
        --list) list="$2"; shift 2 ;;
        -h|--help) sed -n '5,23p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2
if [ ! -f "$build_dir/build.ninja" ] && [ ! -f "$build_dir/Makefile" ]; then
    echo "qmllint-ratchet: $build_dir is not a configured build folder" >&2
    exit 2
fi
command -v python3 >/dev/null 2>&1 || { echo "qmllint-ratchet: python3 is needed" >&2; exit 2; }

# The reports of an earlier run must not count when a module is gone.
rm -f "$build_dir"/*_qmllint.json
if ! cmake --build "$build_dir" --target all_qmllint_json >"$build_dir/qmllint-ratchet.log" 2>&1; then
    tail -n 30 "$build_dir/qmllint-ratchet.log" >&2
    echo "qmllint-ratchet: the all_qmllint_json target failed" >&2
    exit 2
fi

# The Qt version of the qmllint that CMake used (the one of the Qt the tree is built with).
qmllint="$(grep -ho '[^ ]*/qmllint[^ /]*' "$build_dir/qmllint-ratchet.log" | head -n 1)"
[ -n "$qmllint" ] || qmllint="$(command -v qmllint || true)"
version="$("$qmllint" --version 2>/dev/null | grep -Eo '[0-9]+\.[0-9]+\.[0-9]+' | head -n 1)"
if [ -z "$version" ]; then
    echo "qmllint-ratchet: cannot tell the version of qmllint ($qmllint)" >&2
    exit 2
fi
minor="${version%.*}"
baseline="scripts/qmllint-baseline/qt-$minor.txt"
counts="$build_dir/qmllint-counts-qt-$minor.txt"

python3 - "$root" "$build_dir" "$baseline" "$counts" "$version" "$update" "$list" <<'PY'
import collections, glob, json, os, sys

root, build_dir, baseline_path, counts_path, version, update, wanted = sys.argv[1:8]
minor = version.rsplit(".", 1)[0]
reports = sorted(glob.glob(os.path.join(build_dir, "*_qmllint.json")))
if not reports:
    print("qmllint-ratchet: no *_qmllint.json in " + build_dir, file=sys.stderr)
    sys.exit(2)

counts = collections.Counter()
listed = []
files = 0
for report in reports:
    with open(report, encoding="utf-8") as handle:
        data = json.load(handle)
    for entry in data.get("files", []):
        files += 1
        name = os.path.relpath(entry.get("filename", "?"), root)
        for warning in entry.get("warnings", []):
            category = warning.get("id") or "uncategorized"
            counts[category] += 1
            if category == wanted:
                listed.append("%s:%s: %s" % (name, warning.get("line", "?"), warning.get("message", "")))

if wanted:
    print("\n".join(listed))
    sys.exit(0)

def write(path):
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "w", encoding="utf-8") as handle:
        # The header of the baseline file (the tag is split so that REUSE does not read it as this script's own).
        handle.write("# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors\n")
        handle.write("# SPDX-License-" + "Identifier: GPL-2.0-or-later\n")
        handle.write("#\n# qmllint warnings per category with Qt %s (scripts/qmllint-ratchet.sh). A count may only go down;\n" % minor)
        handle.write("# after fixing warnings: scripts/qmllint-ratchet.sh --update\n")
        for category in sorted(counts):
            handle.write("%s %d\n" % (category, counts[category]))

total = sum(counts.values())
print("qmllint %s: %d warning(s) in %d file(s)" % (version, total, files))
write(counts_path)

if update == "1":
    write(baseline_path)
    print("qmllint-ratchet: baseline written to " + baseline_path)
    sys.exit(0)

if not os.path.exists(baseline_path):
    for category in sorted(counts):
        print("  %-32s %5d" % (category, counts[category]))
    message = ("no qmllint baseline for Qt %s (%s): report only. Check in %s as that file to turn the ratchet on."
               % (minor, baseline_path, os.path.relpath(counts_path, root) if os.path.isabs(counts_path) else counts_path))
    print(("::warning::" if os.environ.get("GITHUB_ACTIONS") else "qmllint-ratchet: ") + message)
    sys.exit(0)

baseline = {}
with open(baseline_path, encoding="utf-8") as handle:
    for line in handle:
        line = line.strip()
        if line and not line.startswith("#"):
            category, _, number = line.rpartition(" ")
            baseline[category] = int(number)

up, down = [], []
for category in sorted(set(counts) | set(baseline)):
    now, before = counts.get(category, 0), baseline.get(category, 0)
    mark = ""
    if now > before:
        mark = "  UP by %d" % (now - before)
        up.append(category)
    elif now < before:
        mark = "  down by %d" % (before - now)
        down.append(category)
    print("  %-32s %5d  (baseline %5d)%s" % (category, now, before, mark))

if up:
    print("qmllint-ratchet: FAILED, more warnings than the baseline in: " + ", ".join(up))
    print("  see them with: scripts/qmllint-ratchet.sh --build-dir %s --list %s" % (build_dir, up[0]))
    sys.exit(1)
if down:
    print("qmllint-ratchet: fewer warnings than the baseline (%s): lower it with scripts/qmllint-ratchet.sh --update"
          % ", ".join(down))
print("qmllint-ratchet: ok (total %d, baseline %d)" % (total, sum(baseline.values())))
PY

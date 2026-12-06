#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Lists the test functions that skipped themselves (QSKIP) in the last ctest run of a build folder, or in QtTest logs.
# A skipped test is a passed test for ctest, so a run without a GPU, a video backend or an optional library looks as
# green as a full one; this makes the difference visible. In GitHub Actions the list also goes to the job summary.
#
#   scripts/list-skipped-tests.sh BUILD_DIR [LOG...]
#
# BUILD_DIR  reads BUILD_DIR/Testing/Temporary/LastTest.log (ctest keeps every test's output there)
# LOG        further QtTest text logs to read (the Windows job writes one per test program)
#
# Always exits 0: skips are information, not a failure (NCP_REQUIRE_GPU=1 and NCP_REQUIRE_MEDIA_BACKEND=1 turn the
# skips for a missing GPU or video backend into failures where a machine must have them).

set -uo pipefail

build_dir="${1:-build/dev-debug}"
[ $# -gt 0 ] && shift
logs=()
[ -f "$build_dir/Testing/Temporary/LastTest.log" ] && logs+=("$build_dir/Testing/Temporary/LastTest.log")
for log in "$@"; do [ -f "$log" ] && logs+=("$log"); done
if [ ${#logs[@]} -eq 0 ]; then
    echo "skipped tests: no test log in $build_dir"
    exit 0
fi

# QtTest prints "SKIP   : Class::function(data) reason".
list="$(cat "${logs[@]}" | tr -d '\r' | sed -n 's/^SKIP *: //p' | sort -u)"
count="$(printf '%s' "$list" | grep -c . || true)"
printf '\n==> skipped test functions: %s\n' "$count"
[ "$count" -gt 0 ] && printf '%s\n' "$list" | sed 's/^/  /'
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    {
        echo "### Skipped test functions: $count"
        echo
        if [ "$count" -gt 0 ]; then
            printf '%s\n' "$list" | sed 's/^/- `/; s/$/`/'
        else
            echo "None: every test function ran."
        fi
        echo
    } >> "$GITHUB_STEP_SUMMARY"
fi
exit 0

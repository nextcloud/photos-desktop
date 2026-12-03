#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The local check of SPEC §11.1: format, lint, a build with warnings as errors, the unit tests, REUSE. The same steps
# as CI (.github/workflows/build.yml), for a machine or VM without it. Exits non-zero when a step fails.
#
#   scripts/check.sh [--preset NAME] [--jobs N] [--base REF] [--skip-format] [--skip-tidy] [--skip-tests] [--skip-reuse]
#
# --preset   configure preset of CMakePresets.json (default dev-debug); the build goes to build/<preset>
# --jobs     parallel build and test jobs (default: the number of cores)
# --base     git ref the changes are compared with (default: the merge base with origin/main, else main);
#            uncommitted changes always count. clang-format checks the changed lines only (git clang-format), because
#            most of the code predates the checked-in .clang-format; clang-tidy checks the changed .cpp files.
#
# Optional tools are skipped with a notice when they are not installed: clang-format (git clang-format), clang-tidy,
# reuse.
# On macOS, Homebrew's SQLite and prefix are added to CMAKE_PREFIX_PATH when it is not set.

set -uo pipefail

preset=dev-debug
jobs=""
base=""
skip_format=0
skip_tidy=0
skip_tests=0
skip_reuse=0

usage() { sed -n '7,19p' "$0" | sed 's/^# \{0,1\}//'; }

while [ $# -gt 0 ]; do
    case "$1" in
        --preset) preset="$2"; shift 2 ;;
        --jobs|-j) jobs="$2"; shift 2 ;;
        -j*) jobs="${1#-j}"; shift ;;
        --base) base="$2"; shift 2 ;;
        --skip-format) skip_format=1; shift ;;
        --skip-tidy) skip_tidy=1; shift ;;
        --skip-tests) skip_tests=1; shift ;;
        --skip-reuse) skip_reuse=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2

if [ -z "$jobs" ]; then
    jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
fi
build_dir="build/$preset"

failed=()
step() { printf '\n==> %s\n' "$*"; }
fail() { echo "FAILED: $*"; failed+=("$*"); }

if [ -z "$base" ]; then
    for candidate in origin/main main; do
        if git rev-parse --verify -q "$candidate" >/dev/null; then
            base="$(git merge-base HEAD "$candidate")"
            break
        fi
    done
fi
[ -z "$base" ] && base=HEAD

# Files changed against the base, plus uncommitted and untracked ones.
changed_files() {
    local ref="$base"
    {
        [ -n "$ref" ] && git diff --name-only --diff-filter=ACMR "$ref" -- "$@"
        git diff --name-only --diff-filter=ACMR HEAD -- "$@"
        git ls-files --others --exclude-standard -- "$@"
    } | sort -u | while read -r f; do [ -f "$f" ] && echo "$f"; done
}

cxx_changed="$(changed_files '*.cpp' '*.h' '*.mm')"

# 1. Format: the changed lines of C++ files
if [ "$skip_format" = 1 ]; then
    step "clang-format: skipped"
elif ! command -v clang-format >/dev/null 2>&1 || ! git clang-format -h >/dev/null 2>&1; then
    step "clang-format: clang-format or git-clang-format not installed, skipped"
elif [ -z "$cxx_changed" ]; then
    step "clang-format: no changed C++ files"
else
    step "clang-format on the changed lines of $(echo "$cxx_changed" | wc -l | tr -d ' ') file(s) (since $(git rev-parse --short "$base"))"
    format_diff="$(git clang-format --diff --extensions cpp,h,mm "$base" 2>&1)"
    if [[ "$format_diff" == diff* ]]; then
        echo "$format_diff"
        fail "clang-format (fix with: git clang-format $base)"
    else
        echo "$format_diff"
    fi
fi

# 2. Configure and build with warnings as errors
if [ "$(uname)" = Darwin ] && [ -z "${CMAKE_PREFIX_PATH:-}" ] && command -v brew >/dev/null 2>&1; then
    CMAKE_PREFIX_PATH="$(brew --prefix sqlite 2>/dev/null);$(brew --prefix)"
    export CMAKE_PREFIX_PATH
fi
step "configure ($preset)"
if ! cmake --preset "$preset" -DNCP_WARNINGS_AS_ERRORS=ON; then
    fail "configure"
    printf '\ncheck.sh: FAILED (%s)\n' "${failed[*]}"
    exit 1
fi
step "build ($jobs jobs)"
if ! cmake --build "$build_dir" --parallel "$jobs"; then
    fail "build"
fi

# 3. Lint (after the build: clang-tidy needs compile_commands.json and the generated headers)
if [ "$skip_tidy" = 1 ]; then
    step "clang-tidy: skipped"
elif ! command -v clang-tidy >/dev/null 2>&1; then
    step "clang-tidy: not installed, skipped"
else
    tidy_files="$(echo "$cxx_changed" | grep -E '\.cpp$' || true)"
    if [ -z "$tidy_files" ]; then
        step "clang-tidy: no changed .cpp files"
    else
        step "clang-tidy on $(echo "$tidy_files" | wc -l | tr -d ' ') changed file(s)"
        # Findings are warnings (.clang-tidy has no WarningsAsErrors); a non-zero exit means clang-tidy itself failed.
        echo "$tidy_files" | xargs -P "$jobs" -n 4 clang-tidy -p "$build_dir" --quiet || fail "clang-tidy"
    fi
fi

# 4. Unit tests
if [ "$skip_tests" = 1 ]; then
    step "unit tests: skipped"
elif [[ " ${failed[*]-} " == *" build "* ]]; then
    step "unit tests: skipped (the build failed)"
else
    step "unit tests"
    ctest --test-dir "$build_dir" --output-on-failure --parallel "$jobs" || fail "unit tests"
fi

# 5. REUSE
if [ "$skip_reuse" = 1 ]; then
    step "REUSE: skipped"
elif ! command -v reuse >/dev/null 2>&1; then
    step "REUSE: 'reuse' not installed (pipx install reuse), skipped"
else
    step "REUSE lint"
    reuse lint || fail "REUSE"
fi

# 6. Translations: every .ts file must be well-formed XML (lupdate rewrites them; a broken merge breaks the build late).
step "translation files"
for ts in i18n/*.ts; do
    [ -f "$ts" ] || continue
    if command -v xmllint >/dev/null 2>&1; then
        xmllint --noout "$ts" || fail "translation file $ts"
    elif command -v python3 >/dev/null 2>&1; then
        python3 -c 'import sys, xml.dom.minidom; xml.dom.minidom.parse(sys.argv[1])' "$ts" || fail "translation file $ts"
    fi
done

if [ ${#failed[@]} -gt 0 ]; then
    printf '\ncheck.sh: FAILED (%s)\n' "${failed[*]}"
    exit 1
fi
printf '\ncheck.sh: all checks passed (%s)\n' "$preset"

#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The local check of SPEC §11.1: format, a build with warnings as errors, lint (clang-tidy, qmllint), the unit tests,
# REUSE, the translation files, the version, the layering of the #includes. CI (.github/workflows/build.yml) runs this script for the same steps, so a step means
# the same here and there; what only CI does is listed in docs/TESTING.md. Exits non-zero when a step fails.
#
#   scripts/check.sh [--preset NAME] [--jobs N] [--base REF] [--steps LIST]
#                    [--skip-format] [--skip-tidy] [--skip-qmllint] [--skip-tests] [--skip-reuse] [-- CMAKE_ARGS...]
#
# --preset   configure preset of CMakePresets.json (default dev-debug); the build goes to build/<preset>
# --jobs     parallel build and test jobs (default: the number of cores)
# --base     git ref the changes are compared with (default: the merge base with origin/main, else main);
#            uncommitted changes always count. clang-format checks the changed lines only (git clang-format), because
#            most of the code predates the checked-in .clang-format; clang-tidy checks the changed .cpp files.
# --steps    only these steps, comma separated: format,build,tidy,qmllint,tests,reuse,translations,version,layering
#            (default: all).
#            tidy without build configures the tree and generates the moc files only.
# --         everything after it goes to the configure step (e.g. -- -DNCP_REQUIRE_ALL_DEPS=ON)
#
# A step whose tool is not installed (clang-format with git clang-format, clang-tidy, reuse) is skipped, and the last
# lines say so: "passed" is only said of the steps that ran. With CI=1 in the environment (GitHub Actions sets it) a
# missing tool is a failure instead.
# On macOS, Homebrew's SQLite and prefix are added to CMAKE_PREFIX_PATH when it is not set.

set -uo pipefail

preset=dev-debug
jobs=""
base=""
steps="format,build,tidy,qmllint,tests,reuse,translations,version,layering"
skip_list=""
cmake_args=()

usage() { sed -n '9,25p' "$0" | sed 's/^# \{0,1\}//'; }

while [ $# -gt 0 ]; do
    case "$1" in
        --preset) preset="$2"; shift 2 ;;
        --jobs|-j) jobs="$2"; shift 2 ;;
        -j*) jobs="${1#-j}"; shift ;;
        --base) base="$2"; shift 2 ;;
        --steps) steps="$2"; shift 2 ;;
        --skip-format) skip_list="$skip_list format"; shift ;;
        --skip-tidy) skip_list="$skip_list tidy"; shift ;;
        --skip-qmllint) skip_list="$skip_list qmllint"; shift ;;
        --skip-tests) skip_list="$skip_list tests"; shift ;;
        --skip-reuse) skip_list="$skip_list reuse"; shift ;;
        --) shift; cmake_args=("$@"); break ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

for name in $(echo "$steps" | tr ',' ' '); do
    case "$name" in
        format|build|tidy|qmllint|tests|reuse|translations|version|layering) ;;
        *) echo "unknown step: $name" >&2; usage >&2; exit 2 ;;
    esac
done

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2

if [ -z "$jobs" ]; then
    jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
fi
build_dir="build/$preset"
ci="${CI:-}"
if [ "$ci" = "false" ] || [ "$ci" = "0" ]; then ci=""; fi

failed=()
passed=()
skipped=()
step() { printf '\n==> %s\n' "$*"; }
fail() { echo "FAILED: $*"; failed+=("$*"); }
pass() { passed+=("$*"); }
skip() { printf '\n==> %s: skipped (%s)\n' "$1" "$2"; skipped+=("$1 ($2)"); }
# A tool that is not installed: skipped on a developer's machine, a failure in CI.
missing() {
    if [ -n "$ci" ]; then
        printf '\n==> %s\n' "$1"
        fail "$1 ($2; CI must have it)"
    else
        skip "$1" "$2"
    fi
}
has_step() { case ",$steps," in *",$1,"*) return 0 ;; esac; return 1; }
# wanted STEP NAME: STEP is in --steps and not switched off with --skip-STEP (then it is listed as skipped).
wanted() {
    has_step "$1" || return 1
    case " $skip_list " in *" $1 "*) skip "$2" "--skip-$1"; return 1 ;; esac
    return 0
}
has_failed() { [[ " ${failed[*]-} " == *" $1 "* ]]; }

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
if wanted format clang-format; then
    if ! command -v clang-format >/dev/null 2>&1 || ! git clang-format -h >/dev/null 2>&1; then
        missing clang-format "clang-format or git-clang-format is not installed"
    elif [ -z "$cxx_changed" ]; then
        step "clang-format: no changed C++ files (since $(git rev-parse --short "$base"))"
        pass "clang-format (nothing changed)"
    else
        step "clang-format on the changed lines of $(echo "$cxx_changed" | wc -l | tr -d ' ') file(s) (since $(git rev-parse --short "$base"))"
        format_diff="$(git clang-format --diff --extensions cpp,h,mm "$base" 2>&1)"
        echo "$format_diff"
        if [[ "$format_diff" == diff* ]]; then
            fail "clang-format (fix with: git clang-format $base)"
        else
            pass clang-format
        fi
    fi
fi

# 2. Configure and build with warnings as errors (tidy alone: configure and the generated moc files)
configured=0
configure() {
    if [ "$(uname)" = Darwin ] && [ -z "${CMAKE_PREFIX_PATH:-}" ] && command -v brew >/dev/null 2>&1; then
        CMAKE_PREFIX_PATH="$(brew --prefix sqlite 2>/dev/null);$(brew --prefix)"
        export CMAKE_PREFIX_PATH
    fi
    step "configure ($preset)"
    if cmake --preset "$preset" -DNCP_WARNINGS_AS_ERRORS=ON ${cmake_args[@]+"${cmake_args[@]}"} "$@"; then
        configured=1
    else
        fail configure
    fi
}
if has_step build; then
    configure
    if [ "$configured" = 1 ]; then
        step "build ($jobs jobs)"
        if cmake --build "$build_dir" --parallel "$jobs"; then
            pass "build ($preset, warnings as errors)"
        else
            fail build
        fi
    fi
fi

# 3. Lint (after the build: clang-tidy needs compile_commands.json and the generated headers)
if wanted tidy clang-tidy; then
    tidy_files="$(echo "$cxx_changed" | grep -E '\.cpp$' || true)"
    if ! command -v clang-tidy >/dev/null 2>&1; then
        missing clang-tidy "clang-tidy is not installed"
    elif [ -z "$tidy_files" ]; then
        step "clang-tidy: no changed .cpp files (since $(git rev-parse --short "$base"))"
        pass "clang-tidy (nothing changed)"
    else
        if ! has_step build; then
            configure -DCMAKE_GLOBAL_AUTOGEN_TARGET=ON
            if [ "$configured" = 1 ]; then
                step "moc files for clang-tidy"
                cmake --build "$build_dir" --parallel "$jobs" --target autogen || fail autogen
            fi
        fi
        # Only the files this build compiles: a platform's own files (ShellWinDrag.cpp on Linux, *.mm off macOS) are
        # not in its compile database, and clang-tidy cannot read them without their system headers.
        if [ -f "$build_dir/compile_commands.json" ]; then
            tidy_files="$(echo "$tidy_files" | while IFS= read -r file; do
                [ -n "$file" ] && grep -qF "\"file\": \"$PWD/$file\"" "$build_dir/compile_commands.json" && echo "$file"
            done)"
        fi
        if [ "$configured" != 1 ] || has_failed build || has_failed autogen; then
            skip clang-tidy "no built tree"
        elif [ -z "$tidy_files" ]; then
            pass "clang-tidy (no changed file is compiled on this platform)"
        else
            step "clang-tidy on $(echo "$tidy_files" | wc -l | tr -d ' ') changed file(s)"
            # Findings are warnings (.clang-tidy has no WarningsAsErrors); a non-zero exit means clang-tidy itself failed.
            if echo "$tidy_files" | xargs -P "$jobs" -n 4 clang-tidy -p "$build_dir" --quiet; then
                pass clang-tidy
            else
                fail clang-tidy
            fi
        fi
    fi
fi

# 4. qmllint: no more warnings per category than the baseline (scripts/qmllint-ratchet.sh)
if wanted qmllint "qmllint ratchet"; then
    if [ "$configured" != 1 ] || has_failed build || ! has_step build; then
        skip "qmllint ratchet" "no built tree"
    else
        step "qmllint ratchet"
        scripts/qmllint-ratchet.sh --build-dir "$build_dir" | tee "$build_dir/qmllint-ratchet.out"
        if [ "${PIPESTATUS[0]}" != 0 ]; then
            fail "qmllint ratchet"
        elif grep -q "report only" "$build_dir/qmllint-ratchet.out"; then
            skipped+=("qmllint ratchet (no baseline for this Qt version: counted, not compared)")
        else
            pass "qmllint ratchet"
        fi
    fi
fi

# 5. Unit tests
if wanted tests "unit tests"; then
    if [ "$configured" != 1 ] || has_failed build || ! has_step build; then
        skip "unit tests" "no built tree"
    else
        step "unit tests"
        if ctest --test-dir "$build_dir" --output-on-failure --parallel "$jobs"; then
            pass "unit tests"
        else
            fail "unit tests"
        fi
        # Tests that skipped themselves (no GPU, no video backend, another platform): passed for ctest, shown here.
        scripts/list-skipped-tests.sh "$build_dir" || true
    fi
fi

# 6. REUSE
if wanted reuse REUSE; then
    if ! command -v reuse >/dev/null 2>&1; then
        missing REUSE "'reuse' is not installed (pipx install reuse)"
    else
        step "REUSE lint"
        if reuse lint; then pass REUSE; else fail REUSE; fi
    fi
fi

# 7. Translations: every .ts file must be well-formed XML (lupdate rewrites them; a broken merge breaks the build late).
if has_step translations; then
    if command -v xmllint >/dev/null 2>&1 || command -v python3 >/dev/null 2>&1; then
        step "translation files"
        ts_failed=0
        for ts in i18n/*.ts; do
            [ -f "$ts" ] || continue
            if command -v xmllint >/dev/null 2>&1; then
                xmllint --noout "$ts" || { fail "translation file $ts"; ts_failed=1; }
            else
                python3 -c 'import sys, xml.dom.minidom; xml.dom.minidom.parse(sys.argv[1])' "$ts" || { fail "translation file $ts"; ts_failed=1; }
            fi
        done
        [ "$ts_failed" = 0 ] && pass "translation files"
    else
        missing "translation files" "neither xmllint nor python3 is installed"
    fi
fi

# 8. Version: the AppStream metainfo's newest release is the project version (scripts/release-version.sh).
if has_step version; then
    step "version"
    if scripts/release-version.sh; then pass version; else fail version; fi
fi

# 9. Layering: no layer includes one above it; the ui → net includes do not grow (scripts/check-layering.sh).
if has_step layering; then
    step "layering"
    if scripts/check-layering.sh; then pass layering; else fail layering; fi
fi

join() { local first=1 item; for item in "$@"; do [ "$first" = 1 ] || printf '; '; printf '%s' "$item"; first=0; done; }
printf '\n'
[ ${#passed[@]} -gt 0 ] && printf 'passed:  %s\n' "$(join "${passed[@]}")"
[ ${#skipped[@]} -gt 0 ] && printf 'SKIPPED: %s\n' "$(join "${skipped[@]}")"
if [ ${#failed[@]} -gt 0 ]; then
    printf 'failed:  %s\n' "$(join "${failed[@]}")"
    printf 'check.sh: FAILED (%s)\n' "$preset"
    exit 1
fi
if [ ${#skipped[@]} -gt 0 ]; then
    printf 'check.sh: no failures, but %d step(s) did not run (%s)\n' "${#skipped[@]}" "$preset"
else
    printf 'check.sh: all checks passed (%s)\n' "$preset"
fi

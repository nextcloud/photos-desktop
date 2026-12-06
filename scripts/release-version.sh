#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The version of the project, in one place. The source of truth is project(VERSION) in the top-level CMakeLists.txt;
# this script checks what must agree with it and derives the forms the packages need.
#
#   scripts/release-version.sh                    check: the newest <release> of the AppStream metainfo is the
#                                                 project version
#   scripts/release-version.sh VERSION [--strict] the same, and VERSION (SemVer, e.g. 0.2.0 or 0.2.0-beta.1; a leading
#                                                 "v" is dropped) must have the project version as its numeric part.
#                                                 Prints the derived values as key=value lines (for GITHUB_OUTPUT):
#                                                   version     0.2.0-beta.1
#                                                   numeric     0.2.0
#                                                   msi         0.2.0.101   (see below)
#                                                   prerelease  true
#
# Without --strict a mismatch is a warning (a trial run of the release workflow with another version); with it, an
# error (a tag). A VERSION that is not SemVer is always an error.
#
# msi: Windows Installer versions are numbers only, and it compares just the first three fields. A final release
# keeps its three fields (0.2.0). A pre-release gets a fourth field so that "Installed apps" shows which one is
# installed: alpha.N -> N, beta.N -> 100+N, rc.N -> 200+N, anything else -> N (N at most 99). The fourth field does not
# make one pre-release newer than another for Windows Installer; AllowSameVersionUpgrades in NextcloudPhotos.wxs is
# what lets them replace each other.

set -uo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2

version=""
strict=0
for argument in "$@"; do
    case "$argument" in
        --strict) strict=1 ;;
        -h|--help) sed -n '5,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "unknown option: $argument" >&2; exit 2 ;;
        *) version="${argument#v}" ;;
    esac
done

problems=0
problem() {
    problems=$((problems + 1))
    if [ -n "${GITHUB_ACTIONS:-}" ]; then
        if [ "$strict" = 1 ] || [ "$2" = always ]; then echo "::error::$1" >&2; else echo "::warning::$1" >&2; fi
    else
        echo "release-version: $1" >&2
    fi
}

project="$(sed -n '/^project(/,/)/p' CMakeLists.txt | grep -Eo 'VERSION +[0-9]+\.[0-9]+\.[0-9]+' | head -n 1 | grep -Eo '[0-9.]+$')"
if [ -z "$project" ]; then
    echo "release-version: no project(VERSION x.y.z) in CMakeLists.txt" >&2
    exit 2
fi
metainfo_file=packaging/linux/com.nextcloud.photos.metainfo.xml
metainfo="$(grep -Eo '<release [^>]*version="[^"]+"' "$metainfo_file" | head -n 1 | sed 's/.*version="//; s/"$//')"

fatal=0
if [ "$metainfo" != "$project" ]; then
    problem "the newest <release> in $metainfo_file is '$metainfo', the project version (CMakeLists.txt) is $project" metainfo
    [ -z "$version" ] && fatal=1
fi

if [ -z "$version" ]; then
    [ "$fatal" = 1 ] && exit 1
    echo "release-version: project $project, metainfo $metainfo: ok"
    exit 0
fi

semver='^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$'
if ! [[ "$version" =~ $semver ]]; then
    problem "'$version' is not a SemVer version (x.y.z or x.y.z-pre.N)" always
    exit 1
fi
numeric="${version%%-*}"
if [ "$numeric" != "$project" ]; then
    problem "version $version does not belong to the project version $project (CMakeLists.txt): bump project(VERSION) and the metainfo's <release> first" tag
fi

msi="$numeric"
prerelease=false
if [ "$version" != "$numeric" ]; then
    prerelease=true
    pre="${version#*-}"
    number="$(echo "$pre" | grep -Eo '[0-9]+' | tail -n 1)"
    number="${number:-0}"
    number=$((10#$number))
    if [ "$number" -gt 99 ]; then
        problem "the pre-release number $number of $version is above 99 (the MSI's fourth version field has no room for it)" always
        exit 1
    fi
    case "$pre" in
        alpha*) offset=0 ;;
        beta*) offset=100 ;;
        rc*) offset=200 ;;
        *) offset=0 ;;
    esac
    msi="$numeric.$((offset + number))"
fi

echo "version=$version"
echo "numeric=$numeric"
echo "msi=$msi"
echo "prerelease=$prerelease"

if [ "$problems" -gt 0 ] && [ "$strict" = 1 ]; then
    exit 1
fi
exit 0

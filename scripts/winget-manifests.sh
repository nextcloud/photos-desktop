#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Writes the three winget manifests of a release from the templates in packaging/windows/winget/ and the built MSI.
#
#   scripts/winget-manifests.sh VERSION MSI_FILE MSI_VERSION OUT_DIR [REPOSITORY]
#
# VERSION      the release's version (0.2.0, 0.2.0-beta.1): winget's PackageVersion and the tag v<VERSION>
# MSI_FILE     the MSI as it is attached to the release; its SHA-256 and its file name go into the manifest
# MSI_VERSION  the version inside the MSI (scripts/release-version.sh prints it as msi=)
# OUT_DIR      where the manifests are written (created)
# REPOSITORY   owner/name on GitHub whose release has the MSI (default nextcloud/photos-desktop)
#
# The hash is that of the file given: sign the MSI before this runs, or run it again on the signed file.

set -euo pipefail

if [ $# -lt 4 ]; then
    sed -n '5,15p' "$0" | sed 's/^# \{0,1\}//' >&2
    exit 2
fi
version="$1"
msi="$2"
msi_version="$3"
out="$4"
repository="${5:-nextcloud/photos-desktop}"
templates="$(cd "$(dirname "$0")/../packaging/windows/winget" && pwd)"

[ -f "$msi" ] || { echo "winget-manifests: no such file: $msi" >&2; exit 1; }
if command -v sha256sum >/dev/null 2>&1; then
    sha256="$(sha256sum "$msi" | cut -d' ' -f1)"
else
    sha256="$(shasum -a 256 "$msi" | cut -d' ' -f1)"
fi
sha256="$(echo "$sha256" | tr '[:lower:]' '[:upper:]')"
url="https://github.com/$repository/releases/download/v$version/$(basename "$msi")"

mkdir -p "$out"
for template in "$templates"/*.yaml.in; do
    target="$out/$(basename "${template%.in}")"
    # The templates' own header (SPDX, the TEMPLATE note) stays out: a manifest starts at its schema line.
    sed -n '/^# yaml-language-server/,$p' "$template" |
        sed -e "s|@VERSION@|$version|g" -e "s|@DISPLAY_VERSION@|$msi_version|g" -e "s|@INSTALLER_URL@|$url|g" -e "s|@SHA256@|$sha256|g" > "$target"
    if grep -q '@[A-Z_]*@' "$target"; then
        echo "winget-manifests: a placeholder is left in $target" >&2
        exit 1
    fi
done
ls -1 "$out"

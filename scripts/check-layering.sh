#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The layering of SPEC §4.1, checked on the #include lines (the CMake links are all PUBLIC, so the compiler lets every
# layer include every other one):
#
#   model < domain < net < store < media < backup | edit < core < platform < ui < app
#
# as the libraries link in src/CMakeLists.txt and src/*/CMakeLists.txt (backup and edit both sit on media and know
# nothing of each other; the screen saver is a program of its own on store and media).
#
#  1. A layer that includes a header of a layer above it (or of its sibling) FAILS the check.
#  2. ui may include net today, but should not (view models talk to core and store): the number of such #include
#     lines is counted and compared with scripts/layering-baseline. More than the baseline fails; fewer says so, and
#     `--update-baseline` writes the new number, so it can only go down.
#
#   scripts/check-layering.sh [--update-baseline]

set -uo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2
baseline_file=scripts/layering-baseline
update=0
[ "${1:-}" = "--update-baseline" ] && update=1

rank() {
    case "$1" in
        model) echo 0 ;;
        domain) echo 1 ;;
        net) echo 2 ;;
        store) echo 3 ;;
        media) echo 4 ;;
        backup|edit) echo 5 ;;
        core) echo 6 ;;
        platform) echo 7 ;;
        ui) echo 8 ;;
        app|screensaver) echo 9 ;;
        *) echo -1 ;;
    esac
}

# Every '#include "<layer>/…"' below src/, as "<file>:<line>:<included layer>". Headers of the own folder are
# included without the folder's name and are no one's business.
includes() {
    grep -rnE '^[[:space:]]*#[[:space:]]*include[[:space:]]+"(model|domain|net|store|media|backup|edit|core|platform|ui|app)/' \
        src --include='*.h' --include='*.cpp' --include='*.mm' 2>/dev/null |
        sed -E 's/^([^:]+):([0-9]+):[[:space:]]*#[[:space:]]*include[[:space:]]+"([a-z]+)\/.*$/\1:\2:\3/'
}

violations=0
ui_net=0
while IFS=: read -r file line included; do
    [ -n "$file" ] || continue
    layer="${file#src/}"
    layer="${layer%%/*}"
    from="$(rank "$layer")"
    to="$(rank "$included")"
    [ "$from" -ge 0 ] && [ "$to" -ge 0 ] || continue
    [ "$layer" = "$included" ] && continue
    # The screen saver links store and media only.
    if [ "$layer" = screensaver ] && [ "$to" -gt 4 ]; then
        echo "$file:$line: the screen saver includes $included/ (it is built on store and media)"
        violations=$((violations + 1))
        continue
    fi
    if [ "$to" -ge "$from" ]; then
        echo "$file:$line: $layer/ includes $included/, which is not below it"
        violations=$((violations + 1))
    fi
    if [ "$layer" = ui ] && [ "$included" = net ]; then
        ui_net=$((ui_net + 1))
    fi
done < <(includes)

status=0
if [ "$violations" -gt 0 ]; then
    echo "layering: $violations include(s) of a layer that is not below the including one (SPEC §4.1)"
    status=1
fi

baseline=""
[ -f "$baseline_file" ] && baseline="$(grep -E '^ui-net=' "$baseline_file" | head -n 1 | cut -d= -f2)"
if [ "$update" = 1 ]; then
    {
        # Split so that REUSE does not read these two lines as this script's own header.
        spdx="SPDX"
        echo "# ${spdx}-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors"
        echo "# ${spdx}-License-Identifier: GPL-2.0-or-later"
        echo "#"
        echo "# The number of #include lines in src/ui that name a header of src/net (scripts/check-layering.sh)."
        echo "# It may only go down: lower it with scripts/check-layering.sh --update-baseline."
        echo "ui-net=$ui_net"
    } > "$baseline_file"
    echo "layering: baseline written (ui → net: $ui_net)"
elif [ -z "$baseline" ]; then
    echo "layering: ui → net includes: $ui_net (no baseline in $baseline_file: counted, not compared)"
elif [ "$ui_net" -gt "$baseline" ]; then
    echo "layering: ui → net includes: $ui_net, the baseline is $baseline: a view model gained a network include."
    echo "          Ask core or store for what it needs instead (SPEC §4.1)."
    status=1
elif [ "$ui_net" -lt "$baseline" ]; then
    echo "layering: ui → net includes: $ui_net, down from $baseline. Lower the baseline:"
    echo "          scripts/check-layering.sh --update-baseline"
else
    echo "layering: ui → net includes: $ui_net (the baseline)"
fi
[ "$status" = 0 ] && echo "layering: no layer includes one above it"
exit "$status"

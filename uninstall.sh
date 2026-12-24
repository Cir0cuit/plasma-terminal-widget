#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Remove both halves. Widget instances have to be removed from the desktop
# first, or plasmashell will show an empty placeholder until it is restarted.
#
#   ./uninstall.sh           remove both at once; there are no other options
set -uo pipefail

if [ $# -gt 0 ]; then
    case "$1" in
        -h | --help)
            sed -n '3,6p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "error: unknown option '$1' (try --help)" >&2
            exit 1
            ;;
    esac
fi

cd "$(dirname "$0")" || exit 1
# shellcheck source=scripts/common.sh
. scripts/common.sh || exit 1

refuse_root

# The engine first: removing it needs root, and where that is refused both
# halves stay. The candidates are resolved, since two can name the same
# directory: on Arch /usr/lib64 is a symlink to /usr/lib.
echo "Removing the QML module..."
mapfile -t qmldirs < <(
    qml_dir_candidates | while read -r qmldir; do
        if [ -n "$qmldir" ] && [ -d "$qmldir/$MODULE_PATH" ]; then
            readlink -f "$qmldir"
        fi
    done | awk '!seen[$0]++'
)
if [ ${#qmldirs[@]} -eq 0 ]; then
    echo "  no installed module found - nothing to remove."
else
    printf "  %s/$MODULE_PATH\n" "${qmldirs[@]}"
    # core/, then the parents it leaves empty. In one command, because su asks
    # for the password every time.
    # shellcheck disable=SC2016 # expanded by sh -c
    as_root sh -c 'core=$1; shift; for dir; do cd "$dir" && rm -rf "$core" && rmdir -p --ignore-fail-on-non-empty "${core%/*}"; done' \
        sh "$MODULE_PATH" "${qmldirs[@]}"
    for qmldir in "${qmldirs[@]}"; do
        if [ -d "$qmldir/$MODULE_PATH" ]; then
            echo "error: the engine could not be removed from $qmldir/$MODULE_PATH" >&2
            echo "       The widget package is still installed too. Run this again to remove both." >&2
            exit 1
        fi
    done
fi

echo "Removing the applet..."
if ! command -v kpackagetool6 >/dev/null 2>&1; then
    echo "  kpackagetool6 not found - skipping (nothing to remove without it)."
elif package_listed; then
    kpackagetool6 --type Plasma/Applet --remove "$APPLET_ID" || true
    if package_listed; then
        echo "error: the widget package could not be removed." >&2
        exit 1
    fi
else
    # kpackagetool6 --remove would report an error for this.
    echo "  not installed."
fi

# Not source-code/ in there: that is a copy of the project, maybe this one.
rm -f "$DATA_DIR/source" "$DATA_DIR/engine.ini"
rmdir "$DATA_DIR" 2>/dev/null

echo "Done. Restart plasmashell: systemctl --user restart plasma-plasmashell.service"

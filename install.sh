#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and install both halves of the widget: the engine for the whole
# system, the widget package for the user who runs this. Run it without sudo;
# it asks for a password itself. To update, use ./update.sh.
#
#   ./install.sh             build and install; there are no other options
set -euo pipefail

if [ $# -gt 0 ]; then
    case "$1" in
        -h | --help)
            sed -n '3,7p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "error: unknown option '$1' (try --help)" >&2
            exit 1
            ;;
    esac
fi

# A stricter umask would leave the build output, and the install manifest
# written as root, readable by their owner alone. sudo applies this umask
# too. The installed engine gets fixed modes in src/CMakeLists.txt.
umask 022

cd "$(dirname "$0")"
# shellcheck source=scripts/common.sh
. scripts/common.sh

refuse_root

# Never put this copy over a newer one: Get New Widgets may have installed a
# newer widget package, and kpackagetool6 --upgrade below does not compare
# versions.
refuse_downgrade

# An earlier run with sudo (1.0 did not refuse one) left build/ to root, and
# cmake would stop halfway with "is not writable". The install manifest is
# always root's: cmake --install writes it as root.
if [ -d build ] && [ -n "$(find build -path build/install_manifest.txt -prune -o ! -user "$(id -u)" -print -quit)" ]; then
    echo "error: build/ has files that belong to root, from an earlier run with sudo." >&2
    echo "       Remove it, then run this again: sudo rm -rf $(printf '%q' "$(pwd)/build")" >&2
    exit 1
fi

# cmake refuses a build/ that was made under another path, before the project
# folder was moved, renamed or copied. The tests are for the same file, so a folder
# reached through a symbolic link keeps its build/.
if [ -f build/CMakeCache.txt ]; then
    made_in=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build/CMakeCache.txt)
    made_as=$(sed -n 's/^CMAKE_CACHEFILE_DIR:INTERNAL=//p' build/CMakeCache.txt)
    if ! [ "$made_in" -ef . ] || ! [ "$made_as" -ef build ]; then
        echo "The project folder was moved, renamed or copied, so build/ is made anew."
        rm -rf ./build
    fi
fi

# Check the tools before cmake does, for a message that names them; cmake
# then looks for the libraries.
configure() {
    local missing=()
    command -v cmake >/dev/null 2>&1 || missing+=("cmake")
    { command -v c++ >/dev/null 2>&1 || command -v g++ >/dev/null 2>&1; } || missing+=("a C++ compiler")
    command -v kpackagetool6 >/dev/null 2>&1 || missing+=("kpackagetool6")
    if [ ${#missing[@]} -gt 0 ]; then
        printf 'Missing: %s\n' "${missing[@]}" >&2
        return 1
    fi
    # -Wno-dev hides warnings meant for the project's developers, not its users.
    cmake -Wno-dev -B build -S . -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPT_BUILD_HARNESS=ON
}

# Configure every time: it is quick on an existing build/, and a first attempt
# that failed (a missing dependency) leaves a build/ with nothing to build.
if ! configure; then
    if ! offer_dependencies || ! configure; then
        echo >&2
        echo "error: the build cannot start, so nothing was installed; the reason is above." >&2
        echo "       The Dependencies section of README.md lists what the build needs." >&2
        exit 1
    fi
fi

# Before the build, so that a wrong password does not cost a whole build. A
# long build can outlast sudo's memory of it; then sudo asks again.
echo "Checking for root rights, which installing the engine needs..."
get_root

# Compile everything on every run. Distributions date package files by when
# they were packaged, so after a system upgrade the new headers can be older
# than the last build here, and make would keep objects made for the old ones.
cmake --build build --clean-first -j"$(nproc)"

# An engine that does not work must not replace one that does.
if [ -z "${PT_SKIP_SELFTEST:-}" ]; then
    echo "Testing the new engine..."
    if ! engine_works; then
        tail -n 15 build/selftest.log >&2
        echo >&2
        echo "error: the new engine did not pass its test, so nothing was installed and the" >&2
        echo "       version you had stays in place. The full log is $(pwd)/build/selftest.log" >&2
        echo "       To install the engine all the same: PT_SKIP_SELFTEST=1 ./install.sh" >&2
        exit 1
    fi
fi

echo "Installing the QML module (needs root: it must land on Qt's import path)..."
until as_root cmake --install build; do
    # A mistyped password, most likely.
    if ! confirm "The engine could not be installed. Try again?"; then
        echo "error: the engine could not be installed; the reason is above." >&2
        exit 1
    fi
done

mkdir -p "$DATA_DIR"
pwd > "$DATA_DIR/source"
rm -f "$DATA_DIR/engine.ini"

echo "Installing the applet for $(id -un)..."
if package_listed; then
    kpackagetool6 --type Plasma/Applet --upgrade package
    fresh=
else
    kpackagetool6 --type Plasma/Applet --install package
    fresh=1
fi

# update.sh gives the advice itself, after the changelog, for a first install
# as well. A blank line here would double the one it prints first.
if [ -z "${PT_UPDATING:-}" ]; then
    echo
    if [ -n "$fresh" ]; then
        echo "Done. Restart plasmashell so it finds the new widget:"
        echo "    systemctl --user restart plasma-plasmashell.service"
        echo "Then add it from the desktop context menu: Add Widgets... -> Terminal"
    else
        echo "Done. Restart plasmashell to load the new version:"
        echo "    systemctl --user restart plasma-plasmashell.service"
    fi
fi

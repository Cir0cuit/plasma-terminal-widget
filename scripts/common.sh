# shellcheck shell=bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Shared by install.sh, update.sh and uninstall.sh. They source it after
# changing to the project folder, so the paths below are relative to that.
# It only defines things; running it on its own does nothing.

APPLET_ID="io.github.cir0cuit.plasmaterminal"
MODULE_PATH="io/github/cir0cuit/plasmaterminal/core"
# "source" holds the folder install.sh last ran from, for the widget's buttons
# that rebuild the engine. "engine.ini" is the widget's own note of loads that
# ended Plasma; a new engine starts without one.
DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/plasma-terminal-widget"

# The widget package and plasmashell belong to the user whose desktop shows
# the widget. As root they would go to root's home, and the build would leave
# files in build/ that the next run as that user cannot overwrite.
refuse_root() {
    if [ "$(id -u)" -eq 0 ]; then
        echo "error: run this as the user whose desktop shows the widget, without sudo." >&2
        echo "       It asks for a password itself for the steps that need root." >&2
        exit 1
    fi
}

# Ask a question that Enter answers with yes. Without a terminal it is a no.
confirm() { # <question>
    local answer
    [ -t 0 ] || return 1
    read -r -p "$1 [Y/n] " answer || {
        echo >&2
        return 1
    }
    case "$answer" in "" | [yY]*) return 0 ;; *) return 1 ;; esac
}

# Settle how as_root works, or stop the script: with sudo, or with su where
# sudo is not installed (a minimal Arch) or refuses this user (Debian set up
# with a root password).
ROOT_TOOL=
get_root() {
    local refused=
    [ -z "$ROOT_TOOL" ] || return 0
    if command -v sudo >/dev/null 2>&1; then
        # After Ctrl-C at the password sudo only fails, and su would be next.
        trap 'exit 130' INT
        # Not `sudo -v`, which can ask for a password that no command needs.
        if sudo true; then
            ROOT_TOOL=sudo
        fi
        trap - INT
        [ -z "$ROOT_TOOL" ] || return 0
        refused=1
    fi
    # Unlike sudo, su reads the password from stdin, so it gets the terminal.
    if command -v su >/dev/null 2>&1 && { : </dev/tty; } 2>/dev/null; then
        if [ -z "$refused" ]; then
            echo "sudo is not installed; su asks for the root password instead." >&2
            ROOT_TOOL=su
        else
            # Tried at once: many systems have no root password.
            echo "sudo did not work, so su is used instead. It asks for the root password," >&2
            echo "now and again for each step that needs root." >&2
            if su root -c true </dev/tty; then
                ROOT_TOOL=su
            fi
        fi
    fi
    if [ -z "$ROOT_TOOL" ]; then
        echo "error: this needs root, and neither sudo nor su worked. Run it in a terminal," >&2
        echo "       as a user who may use sudo or with the root password at hand." >&2
        exit 1
    fi
}

# Run a command as root. The scripts refuse to run as root, so the first
# branch is only a safeguard.
as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
        return
    fi
    get_root
    if [ "$ROOT_TOOL" = su ]; then
        # su keeps the user's PATH. Debian's has no sbin, which dpkg needs.
        su root -c "$(printf '%q ' env "PATH=$PATH:/usr/sbin:/sbin" "$@")" </dev/tty
    else
        sudo "$@"
    fi
}

# For a build that could not start: name the packages from README.md that are
# not installed, with the command that installs them, and offer to run it.
# Fails if nothing was installed; the caller then says where to look.
offer_dependencies() {
    local like packages=() missing=() install=() p as
    # Image-based systems do not install packages this way.
    [ ! -e /run/ostree-booted ] || return 1
    # shellcheck source=/dev/null
    like=$(. /etc/os-release 2>/dev/null && echo " ${ID:-} ${ID_LIKE:-} ") || return 1
    case "$like" in
        *" fedora "*)
            packages=(cmake gcc-c++ qt6-qtbase-devel qt6-qtdeclarative-devel
                qt6-qt5compat-devel kf6-kcoreaddons-devel kf6-kpty-devel)
            install=(dnf install)
            for p in "${packages[@]}"; do
                rpm -q --quiet --whatprovides "$p" 2>/dev/null || missing+=("$p")
            done
            ;;
        *" debian "* | *" ubuntu "*)
            packages=(cmake build-essential qt6-base-dev qt6-declarative-dev
                qt6-5compat-dev libkf6coreaddons-dev libkf6pty-dev)
            install=(apt-get install)
            for p in "${packages[@]}"; do
                [ "$(dpkg-query -W -f '${db:Status-Status}' "$p" 2>/dev/null)" = installed ] || missing+=("$p")
            done
            ;;
        *" arch "*)
            packages=(base-devel cmake qt6-base qt6-declarative qt6-5compat kcoreaddons kpty)
            install=(pacman -S --needed)
            # -T prints the ones that are not installed.
            mapfile -t missing < <(pacman -T "${packages[@]}" 2>/dev/null)
            ;;
    esac
    [ ${#missing[@]} -gt 0 ] || return 1
    as="sudo "
    command -v sudo >/dev/null 2>&1 || as=
    echo
    echo "The build needs packages that are not installed. This installs them, as root:"
    echo "    $as${install[*]} ${missing[*]}"
    confirm "Install them now?" || return 1
    if [ "${install[0]}" = apt-get ]; then
        # Without fresh package lists apt may not find the packages. A
        # repository that does not answer is no reason to stop.
        # shellcheck disable=SC2016 # expanded by sh -c
        as_root sh -c 'apt-get update; exec apt-get install "$@"' sh "${missing[@]}"
    else
        as_root "${install[@]}" "${missing[@]}"
    fi
}

# Load the engine just built in a process of its own and run a shell in it.
# The log is build/selftest.log. --foreground lets Ctrl-C through.
engine_works() {
    [ -x build/pt-harness ] || return 0
    env -u WAYLAND_DISPLAY -u DISPLAY -u QT_QPA_PLATFORMTHEME -u QT_STYLE_OVERRIDE \
        QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QML_DISABLE_DISK_CACHE=1 \
        DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null QT_FORCE_STDERR_LOGGING=1 \
        timeout --foreground -k 5 40 ./build/pt-harness -I build/qml test/selftest.qml > build/selftest.log 2>&1
}

# True if this user has the widget package installed, by kpackagetool6's
# list. grep reads the whole list: under pipefail, one that quit at the first
# match could make kpackagetool6 die of SIGPIPE and turn the match into a no.
package_listed() {
    kpackagetool6 --type Plasma/Applet --list 2>/dev/null | grep -xF "$APPLET_ID" >/dev/null
}

# Where Qt itself says its QML modules live, which is where plasmashell looks.
qt_qml_dirs() {
    local d tool
    for tool in qtpaths6 qmake6; do
        if command -v "$tool" >/dev/null 2>&1; then
            d=$("$tool" -query QT_INSTALL_QML 2>/dev/null) || d=
            if [ -n "$d" ]; then
                printf '%s\n' "$d"
            fi
        fi
    done
}

# Where Qt keeps its QML modules. This is not the same path on every
# distribution - Fedora uses /usr/lib64/qt6/qml, Arch /usr/lib/qt6/qml, Debian
# and Ubuntu a multiarch directory - so ask rather than assume, in the same
# order of confidence CMakeLists.txt uses. Prints one candidate per line;
# duplicates and paths that do not exist are dropped by the caller.
qml_dir_candidates() {
    # What this build tree actually installed, if it is still around. The
    # manifest is only a hint: one written as root under a strict umask cannot
    # be read, and cmake keeps that mode when it writes it again.
    if [ -r build/install_manifest.txt ]; then
        sed -n "s#\(.*\)/${MODULE_PATH}/.*#\1#p" build/install_manifest.txt | sed -n 1p
    fi
    # Ask Qt itself, exactly as the build does.
    qt_qml_dirs
    # Last resort: the layouts the distributions actually use, for a machine
    # where Qt's development tools were never installed or have since gone.
    printf '%s\n' \
        /usr/lib64/qt6/qml \
        /usr/lib/qt6/qml \
        "/usr/lib/$(uname -m)-linux-gnu/qt6/qml"
}

# Print a version as x.y.z: 1.0 recorded only major.minor. Prints nothing for
# anything that is not a version.
normalise_version() {
    case "$1" in
        *[!0-9.]* | .* | *. | *..*) ;;
        *.*.*) printf '%s\n' "$1" ;;
        *.*) printf '%s.0\n' "$1" ;;
    esac
}

# The version of this copy of the project, as x.y.z.
this_version() {
    normalise_version "$(sed -n 's/^project(plasma-terminal-widget VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
}

# The version of the widget package installed for this user, wherever it came
# from (these scripts or Get New Widgets). Nothing if it is not installed.
installed_package_version() {
    local meta="${XDG_DATA_HOME:-$HOME/.local/share}/plasma/plasmoids/$APPLET_ID/metadata.json"
    if [ -f "$meta" ]; then
        normalise_version "$(sed -n 's/.*"Version": *"\([0-9.]*\)".*/\1/p' "$meta" | sed -n 1p)"
    fi
}

# The version of the engine plasmashell would load: the first module directory
# that holds the module's files, trying Qt's own answer first. An empty one,
# as `xargs rm < install_manifest.txt` leaves behind, is no engine. The build
# writes a "version" file next to the plugin since 1.1.0, so a module without
# one is 1.0.0. Nothing if no engine is installed.
installed_engine_version() {
    local qmldir dir types v
    while read -r qmldir; do
        dir=$qmldir/$MODULE_PATH
        if [ -n "$qmldir" ] && { [ -f "$dir/qmldir" ] || [ -f "$dir/version" ]; }; then
            v=
            if [ -f "$dir/version" ]; then
                v=$(normalise_version "$(sed -n 1p "$dir/version")")
            fi
            # 1.0's install.sh, run from an old copy, replaces a newer plugin
            # but leaves its version file behind. 1.0's type description is
            # the one without engineVersion.
            types=$dir/plasmaterminalcoreplugin.qmltypes
            if [ -f "$types" ] && ! grep -q engineVersion "$types"; then
                v=
            fi
            printf '%s\n' "${v:-1.0.0}"
            return 0
        fi
    done < <(
        qt_qml_dirs
        qml_dir_candidates
    )
}

# True if version $1 is newer than version $2.
version_newer() {
    [ "$1" != "$2" ] && [ "$(printf '%s\n' "$1" "$2" | sort -V | tail -n 1)" = "$1" ]
}

# Stop if either installed half is newer than this copy. Get New Widgets can
# install a newer widget package before this copy has it, and kpackagetool6
# --upgrade would put the older one back without a word.
refuse_downgrade() {
    local new package engine half newer
    new=$(this_version)
    if [ -z "$new" ]; then
        echo "error: no version found in CMakeLists.txt; is this the project folder?" >&2
        exit 1
    fi
    package=$(installed_package_version)
    engine=$(installed_engine_version)
    if [ -n "$package" ] && version_newer "$package" "$new"; then
        half="widget package"
        newer=$package
    elif [ -n "$engine" ] && version_newer "$engine" "$new"; then
        half="engine"
        newer=$engine
    else
        return 0
    fi
    echo "error: the installed $half is $newer, newer than this copy ($new)." >&2
    echo "       Get the newer version first: run git pull here, or download the" >&2
    echo "       project again from GitHub. If that does not bring $newer yet, it has" >&2
    echo "       not been published there; run this script again once it has." >&2
    echo "       To go back to this older version on purpose, run ./uninstall.sh" >&2
    echo "       and then this script again, before restarting plasmashell." >&2
    echo "       Leave the widgets on the desktop: they keep their settings." >&2
    exit 1
}

#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What the widget's Install, Update and Rebuild buttons run: open a terminal
# window, get the newest version of the project and run its update.sh, which
# builds the engine and installs both halves.
#
#   build-engine.sh          open a terminal window and work in there
#   build-engine.sh --here   work in this terminal
#
# Exit status 127: no terminal program was found.
set -uo pipefail

url=${PT_REPOSITORY:-https://github.com/Cir0cuit/plasma-terminal-widget.git}
data=${XDG_DATA_HOME:-$HOME/.local/share}/plasma-terminal-widget

if [ "${1:-}" != --here ]; then
    run=(bash "$(readlink -f "$0")" --here)
    # In a scope of its own: update.sh restarts Plasma, and systemd ends
    # everything that Plasma started itself along with it.
    own=()
    if systemd-run --user --scope --quiet true 2>/dev/null; then
        own=(systemd-run --user --scope --quiet)
    fi
    for terminal in "konsole -e" xdg-terminal-exec "ptyxis --" "gnome-terminal --wait --" \
        kitty foot "alacritty -e" "xterm -e"; do
        read -r -a command <<< "$terminal"
        if command -v "${command[0]}" >/dev/null 2>&1; then
            # Waiting for it instead of becoming it, and without the pipes to
            # Plasma: Plasma ends this script when the settings window or the
            # widget goes away, and the build has to survive that. The trap is
            # for Ctrl+C in the window: bash starts a background job with that
            # signal ignored, and not every terminal program sets it back.
            (
                trap - INT QUIT
                exec "${own[@]}" "${command[@]}" "${run[@]}"
            ) </dev/null >/dev/null 2>&1 &
            wait $!
            exit
        fi
    done
    exit 127
fi

# finish <exit status> [message]
finish() {
    exec 9>&-
    echo
    [ -z "${2:-}" ] || printf '%s\n\n' "$2"
    read -r -p "Press Enter to close this window. " _ || true
    exit "$1"
}

confirm() { # <question>
    local answer
    read -r -p "$1 [Y/n] " answer || return 1
    case "$answer" in "" | [yY]*) return 0 ;; *) return 1 ;; esac
}

# A clone of the project, which git pull can bring up to date.
usable() {
    [ -d "$1/.git" ] && [ -f "$1/install.sh" ] &&
        grep -q '^project(plasma-terminal-widget ' "$1/CMakeLists.txt" 2>/dev/null
}

echo "Plasma Terminal: building the terminal engine"
echo

# Every widget and settings page has the button. Nothing that git or update.sh
# leaves running may keep the lock, hence 9>&- below.
if [ -d "${XDG_RUNTIME_DIR:-}" ] && command -v flock >/dev/null 2>&1 &&
    exec 9>"$XDG_RUNTIME_DIR/plasma-terminal-widget.lock" && ! flock -n 9; then
    finish 1 "The engine is being built in another window already."
fi

if ! command -v git >/dev/null 2>&1; then
    install=
    if command -v dnf >/dev/null 2>&1; then
        install="sudo dnf install git"
    elif command -v apt-get >/dev/null 2>&1; then
        install="sudo apt-get install git"
    elif command -v pacman >/dev/null 2>&1; then
        install="sudo pacman -S --needed git"
    fi
    [ -n "$install" ] || finish 1 "git is needed to download the project. Install it, then try again."
    echo "git is needed to download the project."
    confirm "Install it now with \"$install\"?" || finish 1 "Nothing was changed."
    $install || finish 1 "git could not be installed. Nothing else was changed."
fi

# install.sh notes the folder it ran from.
copy=
for dir in "$(cat "$data/source" 2>/dev/null)" "$HOME/plasma-terminal-widget" "$data/source-code"; do
    if [ -n "$dir" ] && usable "$dir"; then
        copy=$dir
        break
    fi
done

if [ -n "$copy" ]; then
    echo "Getting the newest version into $copy"
    if ! GIT_TERMINAL_PROMPT=0 git -C "$copy" pull --ff-only 9>&-; then
        echo
        echo "The newest version could not be downloaded."
        confirm "Go on with the version that is there already?" || finish 1 "Nothing was changed."
    fi
else
    copy=$HOME/plasma-terminal-widget
    [ -e "$copy" ] && copy=$data/source-code
    [ -e "$copy" ] && finish 1 "$copy is in the way: it is not a copy of the project. Move it, then try again."
    echo "This downloads the project to $copy,"
    echo "builds the engine there and installs it."
    confirm "Go on?" || finish 1 "Nothing was changed."
    GIT_TERMINAL_PROMPT=0 git clone "$url" "$copy" 9>&- ||
        finish 1 "The project could not be downloaded. Nothing was changed."
fi

echo
# One command, read as a whole: update.sh replaces this file.
{
    bash "$copy/update.sh" 9>&- || finish 1 "The update did not finish; the reason is above. Your widgets and their settings are unchanged."
    finish 0
}

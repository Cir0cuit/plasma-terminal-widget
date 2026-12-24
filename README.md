# Plasma Terminal Widget

<p>
  <img src="https://img.shields.io/badge/KDE_Plasma-6-1d99f3?logo=kde&logoColor=white" alt="KDE Plasma 6">
  <img src="https://img.shields.io/badge/Qt-6.5%2B-41cd52?logo=qt&logoColor=white" alt="Qt 6.5 or newer">
  <img src="https://img.shields.io/badge/KDE_Frameworks-6-1d99f3?logo=kde&logoColor=white" alt="KDE Frameworks 6">
  <img src="https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FCir0cuit%2Fplasma-terminal-widget%2Fmain%2Fpackage%2Fmetadata.json&query=%24.KPlugin.Version&label=version&color=informational" alt="Current version">
  <a href="https://github.com/Cir0cuit/plasma-terminal-widget/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/Cir0cuit/plasma-terminal-widget/build.yml?branch=main&event=push&label=build&logo=github&logoColor=white" alt="Build status"></a>
  <a href="https://store.kde.org/p/2371024"><img src="https://img.shields.io/badge/KDE_Store-Terminal_Widget-1d99f3?logo=kde&logoColor=white" alt="Terminal Widget on the KDE Store"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-GPL--2.0--or--later-blue" alt="Licence GPL-2.0-or-later"></a>
  <img src="https://img.shields.io/badge/platform-Linux-lightgrey?logo=linux&logoColor=white" alt="Platform Linux">
  <img src="https://img.shields.io/badge/C%2B%2B20%20%2F%20QML-00599c?logo=cplusplus&logoColor=white" alt="Written in C++20 and QML">
</p>

A terminal emulator that lives on the KDE Plasma 6 desktop as an ordinary
widget. Drag it, resize it, put it behind your icons, give it the colours and
font you already use — it behaves like the rest of your desktop, because it is
drawn by the shell itself.

Project page: https://cir0cuit.dev/terminal-widget

Also on the [KDE Store](https://store.kde.org/p/2371024). The store and
*Get New Widgets* install only the widget package; the terminal engine is
built once on your computer, with *Install now* in the widget or with
`./install.sh`, see [Build and install](#build-and-install).

![four terminal widgets, each with its own font, colour scheme and background](doc/multiple-widgets.png)

## Build and install

### Dependencies

Install these first. The build needs CMake 3.20 or newer, a C++ compiler,
Qt 6.5 or newer (Core, Gui, Qml, Quick, Widgets, DBus and Core5Compat) and the
KDE Frameworks 6 libraries KCoreAddons and KPty; git downloads the project. If
a package for the build is missing, `install.sh` prints the command that
installs it on the distributions below and offers to run it.

**Fedora**

```bash
sudo dnf install git cmake gcc-c++ qt6-qtbase-devel \
    qt6-qtdeclarative-devel qt6-qt5compat-devel kf6-kcoreaddons-devel \
    kf6-kpty-devel
```

**Debian / Ubuntu** — Debian 13 or later, Ubuntu 26.04 or later. Debian 12 and
Ubuntu 24.04 ship Qt 6.4 and no KDE Frameworks 6 build of KPty.

```bash
sudo apt install git cmake build-essential qt6-base-dev \
    qt6-declarative-dev qt6-5compat-dev libkf6coreaddons-dev libkf6pty-dev \
    qml6-module-org-kde-notifications
```

The build does not need the last package: it is the QML module for desktop
notifications, which the terminal bell's *System beep* and *Notification* modes
use. A full Plasma desktop already has it; a minimal install may not. On Fedora
and Arch it is part of the KNotifications package, which Plasma itself depends
on.

**Arch**

```bash
sudo pacman -S --needed git base-devel cmake qt6-base qt6-declarative \
    qt6-5compat kcoreaddons kpty
```

`install.sh` also calls `kpackagetool6`, which comes with Plasma 6 itself, so
it is already there on any machine that can run the widget. If it is missing,
it lives in `kpackagetool6` on Debian and Ubuntu and in `kpackage` on Arch.

### Build

```bash
git clone https://github.com/Cir0cuit/plasma-terminal-widget.git
cd plasma-terminal-widget
./install.sh
```

`install.sh` configures and builds the project, then installs both halves: the
QML module with `sudo cmake --install` (it has to land on Qt's import path) and
the applet with `kpackagetool6` for the current user only. It asks for your
password before it builds, because the first of those needs root. Run it as
yourself, not with `sudo`: the applet goes to the user who runs it. Where sudo
is not installed or refuses you, it uses `su`, which asks for root's password
instead, once for each step that needs root.

Restart plasmashell afterwards so it picks up the new QML module:

```bash
systemctl --user restart plasma-plasmashell.service
```

If that command fails because Plasma does not run as a systemd user service on
your system, log out and back in instead.

Then add it from the desktop context menu: *Add Widgets… → Terminal*. To remove
everything again, run `./uninstall.sh` — take the widgets off the desktop
first, or the shell will show an empty placeholder until it is restarted.

### Updating

Updating keeps your widgets and all their settings. From the folder where you
ran `git clone` (usually your home folder), run:

```bash
cd plasma-terminal-widget
git pull && ./update.sh
```

`git pull` downloads the new version, including `update.sh` itself if your
copy is from 1.0, which did not have it. `./update.sh` builds the new version
and installs both halves the way `install.sh` does, so it asks for your
password too. Then it shows what changed and offers to restart plasmashell:
Plasma keeps running the old version until it restarts, and restarting ends
the shells running in terminal widgets, so it asks first.
`./update.sh --restart` and `./update.sh --no-restart` answer in advance.

Before it builds, `update.sh` says what it found: `Updating 1.0.0 -> 1.1.0.`
for an ordinary update, that only the engine is old when *Get New Widgets* has
already updated the widget, or that no engine is installed yet. The changes it
lists afterwards start from the older of the two halves, so an earlier update
from *Get New Widgets* does not hide them.

If the widget package or the engine installed now is newer than the copy in
the folder, `update.sh` and `install.sh` stop and change nothing, so an old
copy never puts an older version back; run `git pull` first. Copies from 1.0
do not check this, so in one of those, run `git pull` before anything else.
To go back to an older version on purpose, run `./uninstall.sh` and then
`./update.sh` (`./install.sh` for 1.0) in a copy of that version, and restart
Plasma only after both. Leave the widgets on the desktop: they keep their
settings.

**Widget updated from Get New Widgets.** *Get New Widgets* and *Discover*
update only the widget package; the engine changes only when it is rebuilt.
Plasma keeps running the old widget until it restarts, and neither of them
tells you to restart it: do that after such an update (see below). If the
engine is then older than the widget, the widget keeps working, and its
settings pages say the engine is outdated and name what on each page waits
for it, such as font styles or the terminal bell. *Update now* on those pages,
or `git pull && ./update.sh` as above, rebuilds the engine and shows what
changed.

**The folder is gone.** Run the first two commands under *Build* again, then
`./update.sh`.

**No engine yet.** If the widget came from *Get New Widgets* and the engine was
never built, press *Install now* in the widget: it opens a terminal window that
downloads the project into your home folder, builds the engine and installs both
halves. By hand, install the dependencies above, run the first two commands
under *Build*, then `./update.sh`.

**Without git.** On GitHub, choose *Code → Download ZIP*, unpack it and run
`./update.sh` in the unpacked folder.

If `git pull` stops with an error:

* **`Your local changes to the following files would be overwritten`** —
  files in the folder were edited. Set the edits aside with `git stash`, then
  run `git pull && ./update.sh` again.
* **`not a git repository`** — the terminal is not in the folder that
  `git clone` created, or the copy was downloaded rather than cloned; for
  that, see *Without git*.

**Restarting plasmashell yourself:**

```bash
systemctl --user restart plasma-plasmashell.service
```

If that command fails because Plasma does not run as a systemd user service on
your system, log out and back in instead.

[CHANGELOG.md](CHANGELOG.md) lists what each version changed, which halves it
touched, and anything an update needs beyond these steps.

## How it works

The terminal view is a `QQuickPaintedItem`, so it is a first-class item in
plasmashell's own scene graph. That has a few practical consequences:

* it moves, resizes and clips with the applet, and stacks correctly against
  other widgets;
* it paints at the screen's device pixel ratio, so text stays crisp on HiDPI
  displays;
* it uses the ordinary Qt clipboard and the ordinary Qt input path, so
  selection, copy, paste and keyboard handling work the way they do in any
  other Qt application.

There is no helper process, no embedded window and no second compositor: the
widget owns a pty directly and paints the characters itself.

| ![the widget in Plasma's edit mode](doc/edit-mode.png) | ![the widget beside stock Plasma widgets](doc/with-plasma-widgets.png) |
| :-- | :-- |
| Plasma's edit mode treats it like any other widget: resize handles, the widget toolbar, and its own configuration dialog. | It sits on the desktop next to the stock system-monitor and calendar widgets, under the same wallpaper and the same stacking rules. |

## Architecture

```
package/                 the plasmoid (QML)  ->  ~/.local/share/plasma/plasmoids/
  contents/ui/main.qml         PlasmoidItem, desktop + panel representations
  contents/ui/TerminalPane.qml header, terminal, search, scrollbar, menus
  contents/ui/Config*.qml      the three settings pages
  contents/ui/EngineStatus.qml settings notice: engine missing or outdated
  contents/ui/EngineInfo.qml   the settings pages' only import of the engine
  contents/ui/version.js       the oldest engine this package works with
  contents/code/build-engine.sh  what the Install, Update and Rebuild buttons run
src/                     the QML module (C++) ->  <Qt QML import path>/io/github/cir0cuit/plasmaterminal/core/
  terminalview.*               QQuickItem: input, focus, clipboard, zoom, search, links
  terminalsessionex.*          the shell session: env, scrollback, resets
  terminalinfo.*               fonts, colour schemes, Konsole profile lookup
  color-schemes/               8 extra schemes on top of the 13 built in
lib/                     terminal core, vendored (GPL-2.0-or-later)
test/                    a standalone host for the terminal item, plus helpers
  unit/                        automatic tests of the engine, run by ctest
  selftest.qml                 what install.sh runs in a new engine first
  update-routes.sh             tests each update path from the previous release
scripts/common.sh        what install.sh, update.sh and uninstall.sh share
install.sh / update.sh / uninstall.sh
```

The QML module has to live on Qt's own import path because that is where
plasmashell resolves imports from; the applet package is per-user. Where that
import path is depends on the distribution — `/usr/lib64/qt6/qml` on Fedora,
`/usr/lib/x86_64-linux-gnu/qt6/qml` on Debian and Ubuntu, `/usr/lib/qt6/qml` on
Arch — so the build and `uninstall.sh` ask Qt itself rather than guessing. That
split is also why the widget cannot be installed from *Get New Widgets* alone:
that route unpacks a QML archive into your home directory, and nothing it
writes is on plasmashell's import path. If the module is missing, the widget
and its settings pages say so and offer to build it rather than failing with an
error box.

Each shell runs in a systemd scope of its own, `plasmaterminal-<pid>.scope`,
instead of plasmashell's service. A restart of Plasma therefore does not end a
tmux server or a detached job started in the terminal, and running out of memory
there does not stop the desktop. `systemctl --user list-units 'plasmaterminal*'`
lists the scopes. Without a systemd user session, the shells stay in the same
group of processes as plasmashell.

### Vendored code and local modifications

`lib/` is the terminal core from KDE's
[qmlkonsole](https://invent.kde.org/utilities/qmlkonsole) 26.08.0 — a Qt6 QML
terminal built on QMLTermWidget and, underneath that, Konsole's VT102
emulation. All the hard work of terminal emulation is theirs; this project
provides the Plasma widget around it.

As required by the GPL, the changes made to that vendored code are listed here
by file and marked `(patched)` in the source.

**Screen and scrollback**

* `Screen.cpp`, `Screen.h`
  * Resizing moves lines into the scrollback one by one instead of writing past
    the end of the line list or cutting off the newest lines. The screen that
    is not shown keeps track of the cursor's line.
  * Clearing the screen adds no blank lines to the scrollback, and scrolling
    several lines up keeps all of them. Inserting and deleting lines and cells
    follows the scroll region and the current background.
  * The sequence that repeats the last character writes one row at most.
  * `displayCharacter()` takes whole characters above U+FFFF.
    `combineCharacter()` adds accents, joiners, variation selectors and skin
    tones to a cell. `splitWideCharacter()` leaves no half of an overwritten
    double-width character.
  * A copied line has no length limit, a double-width character is selected as
    a whole, each row of a rectangle is a line of its own, and joined lines get
    a space between them. The start of a selection moves with its text.
  * When a scrollback file has no room for a line, the lines in it, a selection
    and a view that is scrolled up stay where they are.
  * New `readLine()` and `allDroppedLines()`, for the search.
* `ScreenWindow.cpp`, `ScreenWindow.h` — a selection can start or end below the
  window, and its start is forgotten when the terminal switches between its two
  screens. The characters of the image are marked as in use.
* `Character.h` — the rendition flags have 16 bits, since strikeout, conceal
  and overline did not fit into 8. The table of characters that do not fit into
  a cell is rewritten: it has at most 53,247 entries and drops unused ones when
  it is full. New `cellsInRow()` and `appendCharacter()`.
* `History.cpp`, `History.h` — a line is stored without spare capacity,
  rewrapping does not cut a double-width character in two, the compact format
  keeps 16-bit rendition flags, and characters are marked as in use. The files
  of unlimited scrollback have 64-bit positions, take a line whole or not at all
  when there is no room, and report an error once. On a tmpfs those of one
  terminal stop at 2 GB together.
* `HistorySearch.cpp`, `HistorySearch.h` — rewritten: looks for literal text,
  also across wrapped lines, and works in steps of 5 ms from the event loop.
* `TerminalCharacterDecoder.cpp` — writes the full text of a cell and leaves
  out exactly the empty second cell of a double-width character.
* `konsole_wcwidth.h` — takes whole characters and gives a width to those newer
  than the C library. `string_width()` is removed.
* `BlockArray.cpp` — four block offsets passed to `fseek()` are computed as
  `long`; as `int` they overflow above a 2 GiB history file. The widget does
  not use this history backend.

**Emulation and keys**

* `Emulation.cpp`, `Emulation.h` — holds the table of `Character.h`, passes on
  whole characters, and keeps a UTF-8 character that is cut by the end of a
  read. It tells the screens which of them is shown, and the view whether the
  alternate screen is in use. Requests for another terminal size are not passed
  on. New signals for colour requests and for resetting the cursor.
* `Vt102Emulation.cpp`, `Vt102Emulation.h`
  * The tokenizer works on 32-bit characters. DCS, APC, PM and SOS strings and
    unknown control sequences are read to their end and ignored.
  * Arguments after a colon are told apart from those after a semicolon, for
    underline styles and colours with a colour space. Up to 32 arguments are
    read.
  * `ESC[E` and `ESC[F` are implemented, `ESC[8;…t` is ignored, and the 132
    column switch only clears the screen.
  * Questions for the text, background and cursor colour (OSC 10, 11 and 12)
    are answered; requests to change them are ignored.
  * The cursor shape a program asks for reaches the view. Mouse movement is
    reported only in the modes for it, and a reset switches focus reports off.
* `kb-layouts/default.keytab` — Backspace sends DEL and Ctrl+Backspace Ctrl+H.
  Shift+Left and Shift+Right, and all arrows with Ctrl+Shift or Alt+Shift, are
  sent at the shell prompt too. Shift+PgUp and Shift+PgDn carry their modifier
  in full-screen programs, and F1 to F4 with modifiers send the codes of
  terminfo.

**View**

* `TerminalDisplay.cpp`, `TerminalDisplay.h`
  * Fonts: `drawCharacters()` no longer calls `setBold(false)`, which reset a
    Light or Medium base font to Regular, and raises bold text to Bold only
    from a lighter base. Antialiasing belongs to each view, takes effect at
    once and can be turned back on.
  * Grid: text, backgrounds, cursor, selection and mouse use the column times
    the cell width instead of the sum of glyph widths. A glyph too wide for its
    cells is fitted into them; emoji of a colour font share one pen and a few
    scales, so that Qt draws them from its glyph cache. The column count is
    rounded down, and a repainted area is mapped back to rows with the height
    the layout uses.
  * Box drawing and block characters are painted as shapes in device pixels,
    dim text is mixed with its background, the overline stays inside its cell,
    and the two letters of a flag are drawn as one picture.
  * Cursor: only the focused view blinks, and a zero flash time means no
    blinking. The whole row is repainted, because glyphs can lean out of their
    cells. The normal cursor does not reach into the next row, and changes to
    the bold and full-height cursor settings repaint at once. A shape set by a
    program is kept apart from the user's setting.
  * A view without room for a single character keeps its last grid.
  * Selecting: a drag always selects, Shift+click extends, and a timer scrolls
    while the selection is held beyond the edge. Words include both cells of a
    double-width character, and a triple click reads only the rows that are
    shown. Only what the mouse has selected is copied automatically.
  * Clipboard: pasted text loses its control characters, local files are pasted
    as quoted paths, a drag carries the selected text, and
    `multilinePasteRequested()` lets the widget ask before a paste.
  * Mouse and wheel: a program gets a release only after its press, and
    movement once per character. The wheel sends arrow keys only on the
    alternate screen, and small steps are added up. `acceptsInput()` keeps both
    from the program in read-only mode.
  * Input methods are told where the cursor is, and composed text is drawn.
  * The filters for links are removed. New `readShownLine()`, `markLink()`,
    `unmarkLink()` and `imageUpdated()`, for links in the view.
* `Filter.cpp`, `Filter.h` — removed; `qtermwidget.h` no longer includes them.
* `Links.cpp`, `Links.h` — new, not from upstream: find the address at one
  cell, also across wrapped lines.

**Session and process**

* `Session.cpp`, `Session.h`
  * `COLORFGBG` is appended to a copy of the environment at launch and says
    dark or light according to the view's background.
  * The view gets the bell, colour requests, the cursor shape and the use of
    the alternate screen, and the program gets focus reports.
  * A shell killed by a signal reports that it finished. Only an empty program
    falls back to `$SHELL` or `/bin/sh`.
  * Ending a session does not wait for the process. Data for the shell can
    contain NUL bytes.
  * A destroyed view is forgotten instead of used again.
  * The current folder is that of the nearest parent process that shows one,
    and a pipeline is named after a program that is still running.
* `TerminalSession.cpp`, `TerminalSession.h` — `TERM` is passed to the child
  through the session environment instead of being set on the hosting process.
  New `konsoleSession()`. The destructor sends no hang-up of its own. Unlimited
  scrollback also starts after a scrollback of 0 lines. The unused `search()`
  and its signals are removed.
* `Pty.cpp`, `Pty.h` — new `release()` closes the teletype and leaves the
  process to an object that ends it after 10 seconds, or to a small `/bin/sh`
  process if plasmashell quits first. New `sendAnswer()` drops answers to a
  program that has left 64 KB of input unread.
* `ProcessInfo.cpp`, `ProcessInfo.h` — new `findInGroup()`. The " (deleted)"
  mark of a removed folder is cut from its path.
* `SystemdScope.cpp`, `SystemdScope.h` — new, not from upstream: ask the user's
  systemd for a scope for the shell.
* `CMakeLists.txt` — lists the new files, links Qt D-Bus, and compiles
  `terminal.qrc` with `qt_add_resources`, which copes with brackets and
  apostrophes in the path of the project folder.

## Settings

**Appearance** — follow your Konsole profile font or pick a family, style
(Light, Medium, Italic, … — any weight or italic the family is installed in)
and size, line spacing, colour scheme (that of your Konsole profile, one of the
21 that ship with the widget, or any other that Konsole has installed) with a
preview, widget background (Plasma frame / translucent / none), terminal
opacity, padding, cursor shape, blinking cursor, full-height cursor, bold font
for bold text, glyph antialiasing, title-and-toolbar strip, titles set by
programs, scrollbar and scrollbar auto-hide.

**Shell** — program and arguments, working directory, a command to run at
startup, start-on-load, scrollback lines or unlimited, flow control, and extra
environment variables. In a panel, start-on-load means that the shell starts
when the popup is opened for the first time.

**Behavior** — copy on select, middle-click paste, Ctrl+wheel zoom, word
characters for double-click selection, built-in shortcuts, a question before
pasting more than one line, read-only mode, terminal bell, and what to do when
the shell exits (new session / restart button / leave the last screen).

The question before pasting appears only where the program in the terminal does
not protect pastes itself. Current versions of bash, zsh and fish do, at their
prompt: pasted lines wait there until you press Enter.

Read-only mode sends no keys, pasted or dropped text, clicks or wheel turns to
the program. Selecting, copying, searching, scrolling and zooming keep working,
and Enter does not start a new session after the shell has ended.

Leaving the font and colour scheme unset means *follow my default Konsole
profile*, so the widget matches the terminal you already use — font style
included.

![four widgets with the title strip off and a translucent background](doc/monitoring-dashboard.png)

## Keys and mouse

| Input | Action |
| --- | --- |
| Ctrl+Shift+C or Ctrl+Insert | copy |
| Ctrl+Shift+V or Shift+Insert | paste |
| Ctrl+Shift+F | search the scrollback |
| Ctrl+Shift+`+` / `-` / `0` | zoom in / out / reset |
| Ctrl+wheel | zoom |
| wheel | scroll the scrollback, or the text in full-screen programs such as less |
| Shift+Up / Down, Shift+PgUp / PgDn | scroll by a line / by a page |
| Shift+Home / End | scroll to the start / end |
| Enter, after the shell has ended | start a new session |
| drag | select text |
| double click / triple click | select a word / a line |
| Shift+click | extend the selection |
| Ctrl+Alt+drag | select a rectangle |
| Ctrl+drag on selected text | drag it to another place |
| Ctrl+click on a web address | open it |
| right click | context menu |
| middle click | paste the selection (off by default) |
| drop or paste files | insert their paths, quoted where the shell needs it |

Programs that use the mouse, such as tmux, htop or mc, get the clicks, drags and
wheel turns themselves. Hold Shift there to select text, open the context menu
or paste with the middle button; Ctrl+Shift+click opens a web address.
Full-screen programs also get the keys listed for scrolling.

While Ctrl is held, the `http`, `https` or `mailto` address under the pointer is
underlined. Over an address, the right-click menu also has *Open Link* and
*Copy Link*.

Ctrl+Shift+F, or *Search…* in the menu, opens a search field over the terminal.
Typing finds the last match in view, or the nearest one above it. Enter or Up
goes on upwards, Shift+Enter or Down downwards, both around the ends; Esc closes
it. The text is taken literally.

The shortcuts for copy, paste, search and zoom, and Ctrl+wheel zoom, can be
turned off under **Behavior** if the program in the terminal wants those keys
instead.

The optional strip along the top shows the session title and buttons for copy,
paste, clear-and-reset, restart and *Open in Konsole*, which hands the current
working directory to a real Konsole window. The same entries — plus
*Configure Terminal…* — are on the right-click menu, and they appear again in
Plasma's own widget menu.

![the title strip and its buttons](doc/desktop.png)

## Notes

* Colour schemes are listed and previewed by name; the description field in
  scheme files is not shown.
* The context menu is drawn inside the shell's window rather than as a separate
  popup window, which is how QtQuick Controls popups behave inside a plasmoid.
* Tabs are not implemented.
* Programs such as tmux, less and vim keep their own scrollback, so the search
  finds only what they show on the screen.
* Unlimited scrollback is kept in temporary files, usually in `/tmp`, at 12
  bytes per character. Many distributions, Fedora and Arch among them, keep
  `/tmp` in memory (a tmpfs): each terminal keeps up to 2 GB there. On a disk,
  the scrollback grows beyond 2 GB as long as 4 GB are free. Output after that
  is shown on the screen, but not kept; on a disk it leaves blank lines.
* Links that a program hides behind other text (OSC 8) are not supported.
* Emoji joined into one picture, such as a family, are shown as their parts side
  by side.
* When a session is restarted or its widget removed, a shell that is still
  running after 10 seconds is ended.

## Testing

The automatic tests in `test/unit` check the engine without a window:

```bash
cmake -B build -DPT_BUILD_TESTS=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

`tst_*.cpp` are QtTest programs, one for each part of the terminal, such as
resizing, selecting, keys or ending a session. The build workflow on GitHub
runs them too.

`test/harness.qml` runs the terminal item on its own, outside plasmashell:

```bash
./build/pt-harness -I build/qml test/harness.qml
```

It starts a shell, types through the real key path, resizes the view and
reports what it observed. Qt on Fedora sends messages to the journal when
stderr is not a tty, so read them with `journalctl --user -t pt-harness`.

`test/pointer.sh` moves the pointer to an exact position under KWin, which the
interactive tests need because ydotool emits accelerated relative motion.

`test/update-routes.sh` tests every way to get from the previous release to the
working tree: with `git pull` and `./update.sh`, after a store update of the
widget package, from the store package alone, over a newer installation,
twice in a row, and out again with `./uninstall.sh`. Each route runs in a fresh
rootless podman container on Fedora, Debian, Ubuntu and Arch. The widget itself
runs in a hidden nested Plasma session, on the old engine, the new one and
none. It installs nothing on the machine it runs on and shows no window, but
it keeps its container images (several gigabytes:
`localhost/ptw-update-routes-*` and the distribution images they are built
from) and its compiler caches (the podman volumes
`ptw-update-routes-ccache-*`) between runs; `podman rmi` and
`podman volume rm` remove them. Its header lists the tools it needs.

## How this was built

This widget was written with an AI coding agent — Claude Code — doing the
implementation, under human direction and review. The vendored terminal core is
upstream KDE code; the C++ QML module, the plasmoid and the settings pages are
agent-written.

That is a statement of fact rather than an excuse, but it comes with limits
worth stating plainly, so here is what has actually been run.

It has been built, installed and used on four distributions:

* **Fedora 44** — Plasma 6.7.5 on Wayland, Qt 6.11.2, GCC 16.2.
* **Debian** — Plasma 6.7.4 on Wayland, with the module landing on Debian's
  multiarch QML path rather than Fedora's `lib64`.
* **Arch** — Plasma 6.6.5 on Wayland, Qt 6.11.1, GCC 16.1: an older Plasma and
  a newer compiler than this code was written against.
* **Ubuntu** — with the same apt command as Debian.

On each of them the dependency line installs, the build is clean, the module
lands on that distribution's own import path, and plasmashell loads it with the
widget running a live shell. The store package was installed from *Get New
Widgets* on more than one of them, and the missing-engine placeholder behaves
as designed.

Fedora is where the detail work was checked: sessions start and stop, input and
clipboard go through the real event path, teardown leaves no stray shell
processes, and the widget survives being moved, resized and reconfigured on a
live desktop.

For 1.2.0, `test/update-routes.sh` ran every update route from 1.1.0 on
Fedora 45, Debian 13, Ubuntu 26.04 and Arch, and ran the widget on
Plasma 6.8.4 with the 1.1.0 engine, the 1.2.0 engine and none. The tests in
`test/unit` cover the engine; GitHub runs them on Arch and Fedora Rawhide.

What has not been tried is X11, fractional or 1× scaling, multiple monitors,
and most of the settings in combination with one another. If it misbehaves, the
useful bug report is the one that says what your setup was.

## Contributing

Contributions are welcome. Anything that meets a high quality bar will be
considered and, most likely, merged — a clear description of the problem, a
change that does one thing, and evidence that you ran it.

AI-assisted contributions are equally welcome, on one condition: a human has to
have verified them. Either you understand what the agent produced well enough
to defend it line by line, or you have tested it thoroughly enough to know it
works. Both is better.

What will not be accepted is unverified output submitted on the assumption that
someone else will check it: patches that break existing behaviour, that make
the widget unusable, or that fix bugs which do not exist. Reviewing that costs
more than writing it did, and repeatedly submitting it is grounds for a ban.

If you are unsure whether an idea fits, open an issue before writing the code.

Releases follow the checklist in [doc/releasing.md](doc/releasing.md).

## Credits

The terminal emulation comes from Konsole by way of QMLTermWidget and
qmlkonsole — thanks to Lars Doelle, Robert Knight, Dmitry Zagnoyko, Jonah
Brüchert and everyone else who has worked on them.

## Licence

GPL-2.0-or-later, following the vendored terminal core. See `LICENSE`.

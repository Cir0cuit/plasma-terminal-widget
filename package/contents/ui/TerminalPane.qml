// SPDX-License-Identifier: GPL-2.0-or-later
//
// The full representation: an optional header strip, the terminal itself and
// a scrollbar for the scrollback buffer.
//
// This file must not import a file of this package that an earlier release
// lacked, so it tests the engine for newer features instead of using
// version.js. When Get New Widgets updates the package while Plasma runs, a
// terminal opened afterwards reads this file fresh from disk, but Plasma's QML
// engine still has the old folder listing cached and cannot find new files.

import QtQuick
import QtQuick.Layouts

import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.components as PlasmaComponents
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

import io.github.cir0cuit.plasmaterminal.core as PT

Item {
    id: pane

    readonly property var cfg: Plasmoid.configuration

    // Empty font / colour scheme settings mean "look like the terminal the
    // user already has", i.e. their default Konsole profile.
    // The profile is read again when a session restarts and when a setting
    // of the widget changes, so that a change to it arrives without a restart
    // of Plasma.
    property var konsoleProfile: PT.TerminalInfo.konsoleProfile()
    readonly property var availableSchemes: PT.TerminalInfo.colorSchemes()

    readonly property string fontFamily: {
        if (cfg.fontFamily.length > 0 && familyInstalled(cfg.fontFamily)) {
            return cfg.fontFamily;
        }
        if (konsoleProfile.fontFamily !== undefined && familyInstalled(konsoleProfile.fontFamily)) {
            return konsoleProfile.fontFamily;
        }
        return "Monospace";
    }

    // Engines before 1.1.0 lack the font style lookups, so the terminal keeps
    // the regular face until the engine is rebuilt.
    readonly property bool engineHasFontStyles: typeof PT.TerminalInfo.fontStyleInfo === "function"

    // The style is handed to the terminal as a weight and a slant, not by
    // name, so bold text can still pick the family's real Bold face. An empty
    // style means the regular face - or, while the family itself follows the
    // Konsole profile, whatever style that profile uses.
    readonly property var fontStyleInfo: {
        if (!engineHasFontStyles) {
            return {};
        }
        // A widget created before an update keeps the old settings schema,
        // without fontStyle, until Plasma restarts.
        const style = cfg.fontStyle || "";
        if (style.length > 0) {
            return PT.TerminalInfo.fontStyleInfo(fontFamily, style);
        }
        if (cfg.fontFamily.length === 0 && konsoleProfile.fontWeight !== undefined && konsoleProfile.fontFamily === fontFamily) {
            return {
                weight: konsoleProfile.fontWeight,
                italic: konsoleProfile.fontItalic === true
            };
        }
        return {};
    }
    readonly property int fontWeight: fontStyleInfo.weight !== undefined ? fontStyleInfo.weight : Font.Normal
    readonly property bool fontItalic: fontStyleInfo.italic === true

    readonly property string colorScheme: {
        if (cfg.colorScheme.length > 0 && availableSchemes.indexOf(cfg.colorScheme) >= 0) {
            return cfg.colorScheme;
        }
        if (konsoleProfile.colorScheme !== undefined && availableSchemes.indexOf(konsoleProfile.colorScheme) >= 0) {
            return konsoleProfile.colorScheme;
        }
        return "BreezeModified";
    }
    readonly property var colorSchemeInfo: PT.TerminalInfo.colorSchemeInfo(colorScheme)

    // Transient zoom, deliberately not written back to the configuration.
    property int zoomDelta: 0
    readonly property int baseFontSize: {
        if (cfg.fontSize > 0) {
            return cfg.fontSize;
        }
        if (konsoleProfile.fontSize !== undefined) {
            return konsoleProfile.fontSize;
        }
        return 10;
    }
    readonly property int fontSize: boundedFontSize(baseFontSize + zoomDelta)
    // A size chosen in the settings is the size to show.
    onBaseFontSizeChanged: zoomDelta = 0

    function boundedFontSize(size) {
        return Math.max(4, Math.min(96, size));
    }

    // Steps beyond the smallest and largest size are not counted, so the way
    // back starts at once.
    function zoom(delta) {
        zoomDelta = boundedFontSize(fontSize + delta) - baseFontSize;
    }

    // The live terminal, or null while it is being recreated.
    readonly property PT.TerminalView terminal: terminalLoader.item ? terminalLoader.item.view : null
    readonly property PT.TerminalSession session: terminalLoader.item ? terminalLoader.item.session : null

    property string titleText: i18n("Terminal")
    property bool sessionEnded: false
    // start() is synchronous: a shell that cannot be started never emits
    // started() or finished(), so the result is checked right after it.
    property bool startFailed: false
    property string startError
    // When the last session ended.
    property double endedAt: 0
    // Set once the user asks for a shell, so a recreated terminal starts even
    // with "Start on load" off.
    property bool startRequested: false
    // Whether a terminal takes the keyboard as soon as it exists. The first one
    // does not: main.qml gives it the keyboard when a popup opens, and a click
    // does on the desktop.
    property bool focusNewTerminal: false
    // The first shell waits until the terminal has its size, because what it
    // prints at the start is formatted for the width it finds. In a panel that
    // is when the popup opens for the first time.
    property bool startPending: false
    property bool sizeKnown: false

    // A question shown over the terminal, or null:
    //   text     the question
    //   preview  text to show below it, or ""
    //   accept   the label of the button that goes on
    //   safe     true if Enter may go on at once, otherwise it cancels
    //   action   what to do then
    property var question: null
    // The question is asked while the terminal cannot be seen, for example
    // from the icon's menu in a panel; main.qml opens the popup.
    signal attentionNeeded()

    // The search strip. Engines before 1.2.0 cannot search.
    readonly property bool engineHasSearch: terminal !== null && typeof terminal.find === "function"
    property bool searchOpen: false
    // Kept while the strip is closed.
    property string searchText: ""
    property bool searchMatchCase: false
    property bool searching: false
    property bool searchFailed: false

    // The size hints live on the Loader in main.qml: that is the item the
    // containment lays out, and this one only fills it.

    // ------------------------------------------------------------------
    // helpers

    // Engines before 1.1.0 know a font installed from two foundries only as
    // "Name [Foundry]", so the bare name is also looked up in Qt's own list.
    function familyInstalled(family) {
        return PT.TerminalInfo.hasFamily(family) || Qt.fontFamilies().some(f => f === family || f.startsWith(family + " ["));
    }

    // Shell-style words: quotes may appear anywhere in a word, a backslash
    // escapes outside single quotes, and an unmatched quote is kept as is.
    function parseArguments(text) {
        const out = [];
        const re = /(?:'[^']*'|"(?:\\.|[^"\\])*"|\\.|\S)+/g;
        const part = /'([^']*)'|"((?:\\.|[^"\\])*)"|\\(.)/g;
        let m;
        while ((m = re.exec(text)) !== null) {
            out.push(m[0].replace(part, (s, sq, dq, esc) => sq !== undefined ? sq : dq !== undefined ? dq.replace(/\\([\\"$`])/g, "$1") : esc));
        }
        return out;
    }

    function expandPath(path) {
        const home = PT.TerminalInfo.homeDirectory();
        if (path.length === 0) {
            return home;
        }
        if (path === "~") {
            return home;
        }
        if (path.startsWith("~/")) {
            return home + path.substring(1);
        }
        if (path.startsWith("$HOME")) {
            return home + path.substring(5);
        }
        return path;
    }

    function parseEnvironment(text) {
        const out = [];
        const lines = text.split("\n");
        for (let i = 0; i < lines.length; i++) {
            const line = lines[i].trim();
            if (line.length > 0 && line.indexOf("=") > 0 && !line.startsWith("#")) {
                out.push(line);
            }
        }
        return out;
    }

    function readKonsoleProfile() {
        konsoleProfile = PT.TerminalInfo.konsoleProfile();
    }

    Connections {
        target: pane.cfg
        ignoreUnknownSignals: true
        function onValueChanged() {
            Qt.callLater(pane.readKonsoleProfile);
        }
    }

    function shellQuote(text) {
        return "'" + text.replace(/'/g, "'\\''") + "'";
    }

    function askBeforePaste(text) {
        // Control characters are shown as a mark, since a terminal acts on
        // them; a long text is cut before anything is done to it.
        const preview = text.slice(0, 4000).replace(/\r\n?/g, "\n").replace(/\t/g, "    ").replace(/[\u0000-\u0009\u000b-\u001f\u007f-\u009f]/g, "\ufffd").replace(/\n+$/, "");
        const lines = text.replace(/[\r\n]+$/, "").split(/\r\n|\r|\n/).length;
        ask({
            text: i18np("Paste %1 line into the terminal?", "Paste %1 lines into the terminal?", lines),
            preview: preview,
            accept: i18n("Paste"),
            safe: true,
            action: () => {
                if (pane.terminal) {
                    pane.terminal.pasteText(text);
                }
            }
        });
    }

    // After a restart by itself the new terminal has the keyboard only if the
    // old one had it: the user may be typing in another terminal. The focus
    // flags on the way to it stay set, so nothing has to be done for that.
    function restartSession(byItself) {
        pane.answer(false);
        pane.closeSearch();
        pane.readKonsoleProfile();
        pane.focusNewTerminal = byItself !== true;
        pane.startRequested = true;
        pane.sessionEnded = false;
        pane.startFailed = false;
        terminalLoader.active = false;
        terminalLoader.active = true;
    }

    function focusTerminal() {
        if (questionLoader.item) {
            pane.requestKeyboard();
            // With this reason the button that has the focus shows it.
            questionLoader.item.forceActiveFocus(Qt.TabFocusReason);
        } else if (searchLoader.item && searchLoader.focus) {
            pane.requestKeyboard();
            searchLoader.item.forceActiveFocus();
        } else if (pane.terminal) {
            pane.requestKeyboard();
            pane.terminal.forceActiveFocus();
        }
    }

    function ask(question) {
        // Without the first line a new question would keep the old one's focus.
        pane.question = null;
        pane.question = question;
        pane.focusTerminal();
        if (!pane.visible || !pane.Window.window || !pane.Window.window.visible) {
            pane.attentionNeeded();
        }
    }

    function answer(accepted) {
        const question = pane.question;
        const focused = questionLoader.activeFocus;
        // While the keyboard is in another window or widget, the terminal is
        // only marked as the item that gets it when it comes back.
        if (questionLoader.focus) {
            terminalLoader.focus = true;
        }
        pane.question = null;
        if (focused) {
            pane.focusTerminal();
        }
        if (accepted && question !== null) {
            question.action();
        }
    }

    function openSearch() {
        if (!pane.engineHasSearch) {
            return;
        }
        pane.searchFailed = false;
        pane.searchOpen = true;
        searchLoader.focus = true;
        searchLoader.item.editText();
        pane.focusTerminal();
        if (!pane.visible || !pane.Window.window || !pane.Window.window.visible) {
            pane.attentionNeeded();
        }
    }

    function closeSearch() {
        if (!pane.searchOpen) {
            return;
        }
        const focused = searchLoader.activeFocus;
        // As in answer().
        if (searchLoader.focus) {
            terminalLoader.focus = true;
        }
        pane.searchOpen = false;
        pane.searching = false;
        if (pane.engineHasSearch) {
            pane.terminal.endFind();
        }
        if (focused) {
            pane.focusTerminal();
        }
    }

    // -1 is up, 1 is down, 0 is for text that has just been typed.
    function search(direction) {
        if (!pane.engineHasSearch) {
            return;
        }
        // Set before the call, since the result can come before it returns.
        pane.searching = pane.searchText.length > 0;
        if (!pane.searching) {
            pane.searchFailed = false;
        }
        pane.terminal.find(pane.searchText, direction, pane.searchMatchCase, searchLoader.height);
    }

    function searchFinished(found, covered) {
        pane.searching = false;
        pane.searchFailed = !found;
        searchLoader.atBottom = covered;
    }

    // Restart Session in the menus and the title strip.
    function requestRestart() {
        if (!pane.session || !pane.session.running || !pane.session.hasActiveProcess) {
            restartSession();
            return;
        }
        const program = pane.session.foregroundProcess();
        ask({
            text: program.length > 0 ? i18n("%1 is still running. Restart the session anyway?", program) : i18n("A program is still running. Restart the session anyway?"),
            preview: "",
            accept: i18n("Restart"),
            safe: false,
            action: () => restartSession()
        });
    }

    // A panel refuses the keyboard until a widget in it asks for it. That is
    // for a terminal shown in a wide panel; a popup is a window of its own.
    // Asking makes Plasma focus the first item of the panel, so the terminal
    // takes the focus after it.
    function requestKeyboard() {
        const window = pane.Window.window;
        if (window && (window.flags & Qt.WindowDoesNotAcceptFocus)) {
            Plasmoid.status = PlasmaCore.Types.AcceptingInputStatus;
        }
    }

    // Called later, when the focus has arrived where it is going.
    function releaseKeyboard() {
        if (Plasmoid.status === PlasmaCore.Types.AcceptingInputStatus && !questionLoader.activeFocus && !searchLoader.activeFocus && !(pane.terminal && pane.terminal.activeFocus)) {
            Plasmoid.status = PlasmaCore.Types.ActiveStatus;
        }
    }

    function openInKonsole() {
        let dir = pane.session ? pane.session.workingDirectory() : "";
        if (!dir || dir.length === 0) {
            dir = expandPath(cfg.workingDirectory);
        }
        runCommand("konsole --workdir " + shellQuote(dir));
    }

    function updateTitle() {
        if (!pane.session) {
            return;
        }
        if (cfg.programTitle === true && pane.session.title.length > 0) {
            pane.titleText = pane.session.title;
            return;
        }
        const process = pane.session.foregroundProcess();
        const dir = pane.session.workingDirectory();
        const home = PT.TerminalInfo.homeDirectory();
        let shortDir = dir;
        if (dir === home) {
            shortDir = "~";
        } else if (dir.startsWith(home + "/")) {
            shortDir = "~" + dir.substring(home.length);
        }
        if (process.length > 0 && shortDir.length > 0) {
            pane.titleText = process + " — " + shortDir;
        } else if (shortDir.length > 0) {
            pane.titleText = shortDir;
        } else if (process.length > 0) {
            pane.titleText = process;
        } else {
            pane.titleText = i18n("Terminal");
        }
    }

    // Looked up on first use rather than imported, like the notification
    // below: only "Open in Konsole" needs it, plasma5support is a package of
    // its own, and a missing import would stop the whole terminal from
    // loading. The entries are disabled once it turns out to be missing.
    property var commandRunner: null
    property bool commandRunnerMissing: false

    function runCommand(command) {
        if (commandRunner === null && !commandRunnerMissing) {
            try {
                commandRunner = Qt.createQmlObject("import org.kde.plasma.plasma5support as P5Support\nP5Support.DataSource {\n    engine: \"executable\"\n    onNewData: source => disconnectSource(source)\n}\n", pane, "TerminalPane.qml/commandRunner");
            } catch (error) {
                commandRunnerMissing = true;
                console.warn("Open in Konsole: not available, because the QML module org.kde.plasma.plasma5support cannot be loaded:", error.message);
            }
        }
        if (commandRunner !== null) {
            commandRunner.connectSource(command);
        }
    }

    Timer {
        id: titleTimer
        interval: 2000
        repeat: true
        running: cfg.showHeader && pane.session !== null && pane.session.running
        triggeredOnStart: true
        onTriggered: pane.updateTitle()
    }

    Connections {
        target: cfg.programTitle === true && cfg.showHeader ? pane.session : null
        function onTitleChanged() {
            Qt.callLater(pane.updateTitle);
        }
    }

    // A session that ends must not tear its own item down from inside its
    // finished() handler, so the restart is deferred by one event loop pass.
    Timer {
        id: restartTimer
        interval: 60
        repeat: false
        onTriggered: pane.restartSession(true)
    }

    // "Terminal bell: Notification" and "System beep". Both send an event of
    // Plasma's own, so the widget needs no notification config. The beep is
    // one too, because Qt's reaches a Wayland compositor without naming a
    // window, and KWin then plays it only while Plasma has the focus.
    // The Notification type is looked up on the first bell rather than
    // imported: some distributions ship its QML module separately, and a
    // missing import would stop the whole terminal from loading. The engine
    // beeps by itself then.
    property var bellNotification: null
    property bool bellNotificationMissing: false
    // The event of the last bell until it has closed, and when it was sent.
    property var bellEvent: null
    property double bellEventAt: 0

    function notifyBell() {
        const beep = cfg.bellMode === 0;
        if (!beep) {
            // Nobody has to be told about the terminal they are typing in.
            if (pane.terminal !== null && pane.terminal.activeFocus && pane.Window.active) {
                return;
            }
            // One notification at a time. Not every one is reported as
            // closed, so an old one is replaced.
            if (bellEvent !== null && Date.now() - bellEventAt < 10000) {
                return;
            }
        }
        if (bellNotification === null && !bellNotificationMissing) {
            try {
                bellNotification = Qt.createQmlObject("import QtQml\nimport org.kde.notification\nQtObject {\n    property Component notification: Component {\n        Notification {}\n    }\n}\n", pane, "TerminalPane.qml/bellNotification").notification;
            } catch (error) {
                bellNotificationMissing = true;
                console.warn("Terminal bell: no notifications and no sound of Plasma's, since the QML module org.kde.notification cannot be loaded:", error.message);
                return;
            }
        }
        if (bellNotification === null) {
            return;
        }
        if (bellEvent !== null) {
            bellEvent.destroy();
        }
        updateTitle();
        const event = bellNotification.createObject(pane, {
            componentName: "plasma_workspace",
            eventId: beep ? "beep" : "notification",
            iconName: "utilities-terminal",
            title: pane.titleText,
            text: i18n("The terminal rang its bell")
        });
        event.closed.connect(() => {
            if (pane.bellEvent === event) {
                pane.bellEvent = null;
                event.destroy();
            }
        });
        bellEvent = event;
        bellEventAt = Date.now();
        event.sendEvent();
    }

    // Auto-hide state for the scrollbar: it appears while the pointer is over
    // the widget and for a moment after the view scrolls, so it is visible
    // exactly when it is useful.
    property bool scrollBarActive: false

    Timer {
        id: scrollBarFade
        interval: 1500
        repeat: false
        onTriggered: pane.scrollBarActive = false
    }

    function flashScrollBar() {
        pane.scrollBarActive = true;
        scrollBarFade.restart();
    }

    // Not a MouseArea: the terminal takes the hover events from one behind it.
    HoverHandler {
        id: paneHover
    }

    // ------------------------------------------------------------------
    // layout

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Loader {
            Layout.fillWidth: true
            active: cfg.showHeader
            visible: active
            sourceComponent: headerComponent
        }

        Item {
            id: terminalHost
            Layout.fillWidth: true
            Layout.fillHeight: true

            // The scrollbar lives in a reserved gutter rather than on top of
            // the text, so the last column is never covered.
            RowLayout {
                anchors.fill: parent
                spacing: 0

                Loader {
                    id: terminalLoader
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    focus: true
                    sourceComponent: terminalComponent
                }

                Item {
                    id: scrollGutter
                    Layout.fillHeight: true
                    Layout.preferredWidth: cfg.showScrollBar ? verticalScrollBar.implicitWidth : 0
                    visible: cfg.showScrollBar

                    // The terminal paints only itself.
                    Rectangle {
                        anchors.fill: parent
                        color: pane.colorSchemeInfo.background !== undefined ? pane.colorSchemeInfo.background : "transparent"
                        opacity: cfg.terminalOpacity
                    }

                    // As many lines per notch as over the text.
                    WheelHandler {
                        property real rest: 0

                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: event => {
                            rest += event.angleDelta.y / 120 * Qt.styleHints.wheelScrollLines;
                            const lines = Math.trunc(rest);
                            rest -= lines;
                            if (lines !== 0 && pane.terminal) {
                                pane.terminal.scrollLines(-lines);
                            }
                        }
                    }
                }
            }

            PlasmaComponents.ScrollBar {
                id: verticalScrollBar

                property bool syncing: false

                // Computed on demand rather than bound: this is read from the
                // same signal handler that updates it, and binding evaluation
                // order against that handler is not guaranteed.
                function totalLines() {
                    return pane.terminal ? pane.terminal.lines + pane.terminal.scrollbarMaximum : 0;
                }

                parent: scrollGutter
                anchors {
                    right: parent.right
                    top: parent.top
                    bottom: parent.bottom
                }
                orientation: Qt.Vertical
                interactive: true
                visible: cfg.showScrollBar && pane.terminal !== null && pane.terminal.scrollbarMaximum > 0
                opacity: !cfg.scrollBarAutoHide || paneHover.hovered || pane.scrollBarActive || pressed || hovered ? 1 : 0

                Behavior on opacity {
                    NumberAnimation {
                        duration: Kirigami.Units.shortDuration
                    }
                }

                function syncFromTerminal() {
                    const total = totalLines();
                    if (!pane.terminal || total <= 0) {
                        return;
                    }
                    if (cfg.scrollBarAutoHide && Math.abs(position * total - pane.terminal.scrollbarCurrentValue) > 0.5) {
                        pane.flashScrollBar();
                    }
                    syncing = true;
                    size = Math.min(1, pane.terminal.lines / total);
                    position = Math.max(0, Math.min(1 - size, pane.terminal.scrollbarCurrentValue / total));
                    syncing = false;
                }

                onPositionChanged: {
                    const total = totalLines();
                    if (syncing || !pane.terminal || total <= 0) {
                        return;
                    }
                    const line = Math.round(position * total);
                    if (line !== pane.terminal.scrollbarCurrentValue) {
                        pane.terminal.scrollToLine(line);
                    }
                }
            }

            Connections {
                target: pane.terminal
                function onScrollbarParamsChanged() {
                    verticalScrollBar.syncFromTerminal();
                }
                function onChangedContentSizeSignal(height, width) {
                    verticalScrollBar.syncFromTerminal();
                }
            }

            // The message has the Plasma theme's text colour, so it needs that theme's background.
            Rectangle {
                anchors.fill: placeholder
                anchors.margins: -Kirigami.Units.largeSpacing
                // cornerRadius is new in KDE Frameworks 6.2.
                radius: Kirigami.Units.cornerRadius !== undefined ? Kirigami.Units.cornerRadius : Kirigami.Units.smallSpacing
                color: Kirigami.Theme.backgroundColor
                visible: placeholder.visible
            }

            // Shown when the shell exited and the widget is configured to wait
            // for the user, and before this terminal's shell has been started.
            Loader {
                id: placeholder
                anchors.centerIn: parent
                width: Math.min(parent.width - Kirigami.Units.gridUnit * 2, Kirigami.Units.gridUnit * 20)
                active: pane.sessionEnded || pane.startFailed || (pane.session !== null && pane.session.startedAt === 0 && !pane.startPending)
                visible: active

                readonly property string text: {
                    if (pane.startFailed) {
                        return pane.startError;
                    }
                    return pane.sessionEnded ? i18n("The shell exited") : i18n("Terminal is not running");
                }

                readonly property string hint: cfg.readOnly ? "" : i18n("Press Enter to start a new session.")

                sourceComponent: terminalHost.height < Kirigami.Units.gridUnit * 15 ? compactMessage : fullMessage

                Component {
                    id: fullMessage

                    PlasmaExtras.PlaceholderMessage {
                        iconName: "utilities-terminal"
                        text: placeholder.text
                        explanation: placeholder.hint
                        helpfulAction: Kirigami.Action {
                            icon.name: "system-run"
                            text: pane.sessionEnded ? i18n("Start a new session") : i18n("Start")
                            onTriggered: pane.restartSession()
                        }
                    }
                }

                // In a small widget the message above would reach outside it.
                Component {
                    id: compactMessage

                    RowLayout {
                        spacing: Kirigami.Units.smallSpacing

                        PlasmaComponents.Label {
                            Layout.fillWidth: true
                            text: placeholder.text + (placeholder.hint.length > 0 && terminalHost.height > Kirigami.Units.gridUnit * 8 ? "\n" + placeholder.hint : "")
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            elide: Text.ElideRight
                            maximumLineCount: 5
                        }

                        PlasmaComponents.Button {
                            icon.name: "system-run"
                            text: i18n("Start")
                            onClicked: pane.restartSession()
                        }
                    }
                }
            }

            // Over the text and not above it, because the shell would have to
            // redraw its prompt for another size. It goes to the other end
            // when it would hide the match.
            Loader {
                id: searchLoader

                property bool atBottom: false

                anchors.right: parent.right
                anchors.rightMargin: scrollGutter.width
                y: atBottom ? parent.height - height : 0
                width: Math.min(parent.width - scrollGutter.width, Kirigami.Units.gridUnit * 20)
                active: pane.searchOpen
                visible: active
                onActiveChanged: atBottom = false
                onActiveFocusChanged: Qt.callLater(pane.releaseKeyboard)
                sourceComponent: searchComponent
            }

            // Drawn here like the context menu: a window of its own would close
            // the popup in a panel.
            Loader {
                id: questionLoader
                anchors.fill: parent
                active: pane.question !== null
                visible: active
                onActiveFocusChanged: Qt.callLater(pane.releaseKeyboard)
                sourceComponent: questionComponent
            }
        }
    }

    // ------------------------------------------------------------------
    // question

    Component {
        id: questionComponent

        FocusScope {
            id: questionItem

            // Nothing typed or clicked reaches the terminal meanwhile.
            Keys.onPressed: event => {
                event.accepted = true;
                if (event.key === Qt.Key_Escape) {
                    pane.answer(false);
                } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !event.isAutoRepeat) {
                    pane.answer(acceptButton.activeFocus);
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                hoverEnabled: true
                onPressed: questionItem.forceActiveFocus(Qt.TabFocusReason)
                onWheel: {}
            }

            Rectangle {
                anchors.fill: parent
                color: "black"
                opacity: 0.4
            }

            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - Kirigami.Units.smallSpacing * 2, Kirigami.Units.gridUnit * 24)
                height: Math.min(parent.height - Kirigami.Units.smallSpacing * 2, questionLayout.implicitHeight + questionLayout.anchors.margins * 2)
                radius: Kirigami.Units.cornerRadius !== undefined ? Kirigami.Units.cornerRadius : Kirigami.Units.smallSpacing
                color: Kirigami.Theme.backgroundColor

                ColumnLayout {
                    id: questionLayout
                    anchors.fill: parent
                    anchors.margins: questionItem.height < Kirigami.Units.gridUnit * 10 ? Kirigami.Units.smallSpacing : Kirigami.Units.largeSpacing
                    spacing: anchors.margins

                    PlasmaComponents.Label {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        text: pane.question !== null ? pane.question.text : ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        maximumLineCount: 4
                    }

                    PlasmaComponents.Label {
                        Layout.fillWidth: true
                        visible: text.length > 0 && questionItem.height >= Kirigami.Units.gridUnit * 10
                        text: pane.question !== null ? pane.question.preview : ""
                        textFormat: Text.PlainText
                        font.family: pane.fontFamily
                        elide: Text.ElideRight
                        maximumLineCount: questionItem.height >= Kirigami.Units.gridUnit * 16 ? 6 : 2
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        Layout.maximumWidth: questionLayout.width
                        spacing: Kirigami.Units.smallSpacing

                        PlasmaComponents.Button {
                            id: cancelButton
                            Layout.fillWidth: true
                            text: i18n("Cancel")
                            focus: pane.question !== null && !pane.question.safe
                            KeyNavigation.tab: acceptButton
                            KeyNavigation.right: acceptButton
                            onClicked: pane.answer(false)
                        }

                        PlasmaComponents.Button {
                            id: acceptButton
                            Layout.fillWidth: true
                            text: pane.question !== null ? pane.question.accept : ""
                            focus: pane.question !== null && pane.question.safe
                            KeyNavigation.tab: cancelButton
                            KeyNavigation.left: cancelButton
                            onClicked: pane.answer(true)
                        }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // search

    Component {
        id: searchComponent

        FocusScope {
            id: searchItem

            implicitHeight: searchLayout.implicitHeight + Kirigami.Units.smallSpacing * 2

            function editText() {
                searchField.forceActiveFocus(Qt.ShortcutFocusReason);
                searchField.selectAll();
            }

            // The other keys end here, too: Plasma would act on them.
            Keys.onPressed: event => {
                event.accepted = true;
                switch (event.key) {
                case Qt.Key_Escape:
                    pane.closeSearch();
                    break;
                case Qt.Key_Return:
                case Qt.Key_Enter:
                    if (searchField.activeFocus) {
                        pane.search(event.modifiers & Qt.ShiftModifier ? 1 : -1);
                    } else {
                        pane.Window.activeFocusItem.click();
                    }
                    break;
                case Qt.Key_Up:
                    pane.search(-1);
                    break;
                case Qt.Key_Down:
                    pane.search(1);
                    break;
                case Qt.Key_F:
                    if (cfg.builtInShortcuts && (event.modifiers & Qt.ControlModifier) && (event.modifiers & Qt.ShiftModifier)) {
                        searchItem.editText();
                    }
                    break;
                }
            }

            // As for the terminal.
            PointHandler {
                acceptedButtons: Qt.AllButtons
                onActiveChanged: {
                    if (active) {
                        pane.requestKeyboard();
                    }
                }
            }

            // Clicks beside the buttons do not reach the terminal.
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                hoverEnabled: true
                onWheel: {}
            }

            Rectangle {
                anchors.fill: parent
                radius: Kirigami.Units.cornerRadius !== undefined ? Kirigami.Units.cornerRadius : Kirigami.Units.smallSpacing
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
            }

            ColumnLayout {
                id: searchLayout
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                spacing: 0

                RowLayout {
                    spacing: 0

                    PlasmaComponents.TextField {
                        id: searchField
                        Layout.fillWidth: true
                        Layout.rightMargin: Kirigami.Units.smallSpacing
                        focus: true
                        text: pane.searchText
                        placeholderText: i18n("Search…")
                        maximumLength: 1000
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        KeyNavigation.tab: upButton
                        onTextEdited: {
                            pane.searchText = text;
                            pane.search(0);
                        }
                    }

                    PlasmaComponents.ToolButton {
                        id: upButton
                        icon.name: "go-up"
                        display: PlasmaComponents.AbstractButton.IconOnly
                        text: i18n("Previous match (Enter)")
                        enabled: pane.searchText.length > 0
                        KeyNavigation.tab: downButton
                        onClicked: pane.search(-1)
                        PlasmaComponents.ToolTip.text: text
                        PlasmaComponents.ToolTip.visible: hovered
                        PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    PlasmaComponents.ToolButton {
                        id: downButton
                        icon.name: "go-down"
                        display: PlasmaComponents.AbstractButton.IconOnly
                        text: i18n("Next match (Shift+Enter)")
                        enabled: pane.searchText.length > 0
                        KeyNavigation.tab: caseButton
                        onClicked: pane.search(1)
                        PlasmaComponents.ToolTip.text: text
                        PlasmaComponents.ToolTip.visible: hovered
                        PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    PlasmaComponents.ToolButton {
                        id: caseButton
                        icon.name: "format-text-superscript"
                        display: PlasmaComponents.AbstractButton.IconOnly
                        text: i18n("Match case")
                        checkable: true
                        checked: pane.searchMatchCase
                        KeyNavigation.tab: closeButton
                        onToggled: {
                            pane.searchMatchCase = checked;
                            pane.search(0);
                        }
                        PlasmaComponents.ToolTip.text: text
                        PlasmaComponents.ToolTip.visible: hovered
                        PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    PlasmaComponents.ToolButton {
                        id: closeButton
                        icon.name: "window-close"
                        display: PlasmaComponents.AbstractButton.IconOnly
                        text: i18n("Close (Esc)")
                        KeyNavigation.tab: searchField
                        onClicked: {
                            pane.closeSearch();
                            pane.focusTerminal();
                        }
                        PlasmaComponents.ToolTip.text: text
                        PlasmaComponents.ToolTip.visible: hovered
                        PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }

                PlasmaComponents.Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.smallSpacing
                    // A search that ends at once does not make this flicker.
                    visible: pane.searchFailed || (pane.searching && searchDelay.passed)
                    text: pane.searching && searchDelay.passed ? i18n("Searching…") : i18n("Not found")
                    elide: Text.ElideRight
                    Accessible.role: Accessible.AlertMessage
                }
            }

            Timer {
                id: searchDelay
                property bool passed: false
                interval: 500
                running: pane.searching
                onRunningChanged: {
                    if (running) {
                        passed = false;
                    }
                }
                onTriggered: passed = true
            }
        }
    }

    // ------------------------------------------------------------------
    // header

    Component {
        id: headerComponent

        PlasmaExtras.PlasmoidHeading {
            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing

                PlasmaComponents.Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.smallSpacing
                    text: pane.titleText
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                    textFormat: Text.PlainText
                }

                PlasmaComponents.ToolButton {
                    icon.name: "edit-copy"
                    display: PlasmaComponents.AbstractButton.IconOnly
                    text: i18n("Copy")
                    enabled: pane.terminal !== null && pane.terminal.hasSelection
                    onClicked: {
                        pane.terminal.copy();
                        pane.focusTerminal();
                    }
                    PlasmaComponents.ToolTip.text: text
                    PlasmaComponents.ToolTip.visible: hovered
                    PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                PlasmaComponents.ToolButton {
                    icon.name: "edit-paste"
                    display: PlasmaComponents.AbstractButton.IconOnly
                    text: i18n("Paste")
                    enabled: pane.terminal !== null && !cfg.readOnly
                    onClicked: {
                        pane.terminal.paste();
                        pane.focusTerminal();
                    }
                    PlasmaComponents.ToolTip.text: text
                    PlasmaComponents.ToolTip.visible: hovered
                    PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                PlasmaComponents.ToolButton {
                    icon.name: "edit-clear-history"
                    display: PlasmaComponents.AbstractButton.IconOnly
                    text: i18n("Clear and reset")
                    enabled: pane.session !== null
                    onClicked: {
                        pane.session.clearAll();
                        pane.focusTerminal();
                    }
                    PlasmaComponents.ToolTip.text: text
                    PlasmaComponents.ToolTip.visible: hovered
                    PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                PlasmaComponents.ToolButton {
                    icon.name: "view-refresh"
                    display: PlasmaComponents.AbstractButton.IconOnly
                    text: i18n("Restart session")
                    onClicked: pane.requestRestart()
                    PlasmaComponents.ToolTip.text: text
                    PlasmaComponents.ToolTip.visible: hovered
                    PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                PlasmaComponents.ToolButton {
                    icon.name: "window"
                    display: PlasmaComponents.AbstractButton.IconOnly
                    text: i18n("Open in Konsole")
                    enabled: !pane.commandRunnerMissing
                    onClicked: {
                        pane.openInKonsole();
                        pane.focusTerminal();
                    }
                    PlasmaComponents.ToolTip.text: text
                    PlasmaComponents.ToolTip.visible: hovered
                    PlasmaComponents.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // terminal

    Component {
        id: terminalComponent

        Item {
            id: terminalItem

            property alias view: view
            property alias session: shellSession

            PT.TerminalView {
                id: view
                anchors.fill: parent
                focus: true

                font.family: pane.fontFamily
                font.pointSize: pane.fontSize
                font.weight: pane.fontWeight
                font.italic: pane.fontItalic
                lineSpacing: cfg.lineSpacing
                colorScheme: pane.colorScheme
                backgroundOpacity: cfg.terminalOpacity
                padding: cfg.padding
                cursorShape: cfg.cursorShape
                blinkingCursor: cfg.blinkingCursor
                fullCursorHeight: cfg.fullCursorHeight
                enableBold: cfg.boldIntense
                antialiasText: cfg.antialiasText
                bellMode: cfg.bellMode === 0 && !pane.bellNotificationMissing ? 1 : cfg.bellMode
                wordCharacters: cfg.wordCharacters
                middleClickPaste: cfg.middleClickPaste
                copyOnSelect: cfg.copyOnSelect
                builtInShortcuts: cfg.builtInShortcuts
                wheelZoom: cfg.wheelZoom
                readOnly: cfg.readOnly

                session: PT.TerminalSession {
                    id: shellSession

                    shellProgram: cfg.shellProgram.length > 0 ? cfg.shellProgram : PT.TerminalInfo.defaultShell()
                    shellProgramArgs: pane.parseArguments(cfg.shellArgs)
                    initialWorkingDirectory: pane.expandPath(cfg.workingDirectory)
                    environment: pane.parseEnvironment(cfg.environmentVars)
                    scrollbackLines: cfg.unlimitedScrollback ? -1 : cfg.scrollbackLines
                    flowControl: cfg.flowControl

                    property double startedAt: 0
                    onStarted: startedAt = Date.now()
                    onFinished: {
                        pane.endedAt = Date.now();
                        pane.answer(false);
                        // A program that exits at once would respawn forever;
                        // offer the restart button for it instead.
                        if (cfg.exitAction === 0 && Date.now() - startedAt > 3000) {
                            restartTimer.restart();
                        } else if (cfg.exitAction !== 2) {
                            pane.sessionEnded = true;
                        }
                    }
                }

                onNotifyBell: pane.notifyBell()

                // Enter starts a new session once the old one has ended, but
                // not one that was meant for the program that has just ended.
                // Later, because this item does not survive the restart.
                Keys.enabled: !shellSession.running && !pane.startPending && !cfg.readOnly
                Keys.onPressed: event => {
                    if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter) {
                        return;
                    }
                    event.accepted = true;
                    if (!event.isAutoRepeat && !restartTimer.running && Date.now() - pane.endedAt > 500) {
                        Qt.callLater(pane.restartSession);
                    }
                }

                // Runs before the terminal handles the click.
                PointHandler {
                    acceptedButtons: Qt.AllButtons
                    onActiveChanged: {
                        if (active) {
                            pane.requestKeyboard();
                        }
                    }
                }
                onActiveFocusChanged: Qt.callLater(pane.releaseKeyboard)

                onZoomRequested: delta => pane.zoom(delta)
                onZoomResetRequested: pane.zoomDelta = 0
                onTextDropped: text => {
                    shellSession.sendText(text);
                    view.forceActiveFocus();
                }
                onContextMenuRequested: position => {
                    // Engines before 1.2.0 do not know links.
                    contextMenu.link = typeof view.linkAt === "function" ? view.linkAt(position) : "";
                    const mapped = view.mapToItem(pane, position.x, position.y);
                    contextMenu.x = mapped.x;
                    contextMenu.y = mapped.y;
                    contextMenu.open();
                }

                function startShell() {
                    pane.startPending = false;
                    pane.sizeKnown = true;
                    shellSession.start();
                    pane.startFailed = !shellSession.running;
                    // The settings are bound live; the message must name the ones that failed.
                    if (pane.startFailed) {
                        pane.startError = i18n("Could not start %1 in %2", shellSession.shellProgram, shellSession.initialWorkingDirectory);
                    }
                    if (!pane.startFailed && cfg.startupCommand.length > 0) {
                        startupTimer.start();
                    }
                }

                // While Plasma loads, a widget goes through several sizes
                // within some milliseconds, and the first ones are far below
                // its minimum. One that stays that small gets its shell too.
                Timer {
                    id: sizeTimer
                    interval: view.width > Kirigami.Units.gridUnit * 6 && view.height > Kirigami.Units.gridUnit * 2 ? 100 : 2000
                    onTriggered: view.startShell()
                }

                function waitForSize() {
                    if (pane.startPending && width > 0 && height > 0) {
                        sizeTimer.restart();
                    }
                }

                onWidthChanged: waitForSize()
                onHeightChanged: waitForSize()

                Component.onCompleted: {
                    // Engines before 1.2.0 paste without asking. A widget from
                    // before an update lacks the setting until Plasma restarts.
                    if (typeof view.confirmMultilinePaste === "boolean" && typeof view.pasteText === "function") {
                        view.confirmMultilinePaste = Qt.binding(() => cfg.confirmMultilinePaste === true);
                        view.multilinePasteRequested.connect(pane.askBeforePaste);
                    }
                    if (typeof view.find === "function") {
                        view.findRequested.connect(pane.openSearch);
                        view.findFinished.connect(pane.searchFinished);
                    }
                    if (typeof view.linkAt === "function") {
                        view.linkActivated.connect(address => Qt.openUrlExternally(address));
                    }
                    if (cfg.autoStart || pane.startRequested) {
                        if (pane.sizeKnown) {
                            startShell();
                        } else {
                            pane.startPending = true;
                            waitForSize();
                        }
                    }
                    if (pane.focusNewTerminal) {
                        view.forceActiveFocus();
                    }
                    verticalScrollBar.syncFromTerminal();
                }

                Timer {
                    id: startupTimer
                    interval: 250
                    repeat: false
                    onTriggered: shellSession.sendText(cfg.startupCommand + "\n")
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // context menu

    PlasmaComponents.Menu {
        id: contextMenu

        // The address under the pointer when the menu was opened, or "".
        property string link: ""

        onClosed: pane.focusTerminal()

        PlasmaComponents.MenuItem {
            text: i18n("Open Link")
            icon.name: "internet-services"
            visible: contextMenu.link.length > 0
            height: visible ? implicitHeight : 0
            onTriggered: Qt.openUrlExternally(contextMenu.link)
        }

        PlasmaComponents.MenuItem {
            text: i18n("Copy Link")
            icon.name: "edit-copy-path"
            visible: contextMenu.link.length > 0
            height: visible ? implicitHeight : 0
            onTriggered: pane.terminal.copyText(contextMenu.link)
        }

        PlasmaComponents.MenuSeparator {
            visible: contextMenu.link.length > 0
            height: visible ? implicitHeight : 0
        }

        PlasmaComponents.MenuItem {
            text: i18n("Copy")
            icon.name: "edit-copy"
            enabled: pane.terminal !== null && pane.terminal.hasSelection
            onTriggered: pane.terminal.copy()
        }

        PlasmaComponents.MenuItem {
            text: i18n("Paste")
            icon.name: "edit-paste"
            enabled: pane.terminal !== null && !cfg.readOnly
            onTriggered: pane.terminal.paste()
        }

        PlasmaComponents.MenuItem {
            text: i18n("Search…")
            icon.name: "search"
            visible: pane.engineHasSearch
            height: visible ? implicitHeight : 0
            onTriggered: pane.openSearch()
        }

        PlasmaComponents.MenuSeparator {}

        PlasmaComponents.MenuItem {
            text: i18n("Clear Scrollback and Reset")
            icon.name: "edit-clear-history"
            enabled: pane.session !== null
            onTriggered: pane.session.clearAll()
        }

        PlasmaComponents.MenuItem {
            text: i18n("Restart Session")
            icon.name: "view-refresh"
            onTriggered: pane.requestRestart()
        }

        PlasmaComponents.MenuItem {
            text: i18n("Open in Konsole")
            icon.name: "window"
            enabled: !pane.commandRunnerMissing
            onTriggered: pane.openInKonsole()
        }

        PlasmaComponents.MenuSeparator {}

        PlasmaComponents.MenuItem {
            text: i18n("Configure Terminal…")
            icon.name: "configure"
            onTriggered: Plasmoid.internalAction("configure").trigger()
        }
    }

    // ------------------------------------------------------------------
    // actions offered in Plasma's own widget menu

    // That menu leaves keyboard focus on the desktop when it closes.
    Connections {
        target: Plasmoid
        function onContextualActionsAboutToShow() {
            Qt.callLater(pane.focusTerminal);
        }
    }

    Plasmoid.contextualActions: [
        PlasmaCore.Action {
            text: i18n("Copy")
            icon.name: "edit-copy"
            enabled: pane.terminal !== null && pane.terminal.hasSelection
            onTriggered: pane.terminal.copy()
        },
        PlasmaCore.Action {
            text: i18n("Paste")
            icon.name: "edit-paste"
            enabled: pane.terminal !== null && !cfg.readOnly
            onTriggered: pane.terminal.paste()
        },
        PlasmaCore.Action {
            text: i18n("Search…")
            icon.name: "search"
            visible: pane.engineHasSearch
            onTriggered: pane.openSearch()
        },
        PlasmaCore.Action {
            text: i18n("Clear Scrollback and Reset")
            icon.name: "edit-clear-history"
            enabled: pane.session !== null
            onTriggered: pane.session.clearAll()
        },
        PlasmaCore.Action {
            text: i18n("Restart Session")
            icon.name: "view-refresh"
            onTriggered: pane.requestRestart()
        },
        PlasmaCore.Action {
            text: i18n("Open in Konsole")
            icon.name: "window"
            enabled: !pane.commandRunnerMissing
            onTriggered: pane.openInKonsole()
        }
    ]
}

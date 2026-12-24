// SPDX-License-Identifier: GPL-2.0-or-later
//
// Terminal - a Plasma 6 widget that hosts a real terminal emulator.
//
// The emulator is a QQuickItem from the io.github.cir0cuit.plasmaterminal.core QML module,
// so it lives in plasmashell's own scene graph: it moves, clips, scales and
// stacks exactly like any other widget, and it renders at the screen's device
// pixel ratio instead of being scaled up from a lower-resolution surface.

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts

import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.components as PlasmaComponents
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

PlasmoidItem {
    id: root

    readonly property var cfg: Plasmoid.configuration

    Plasmoid.icon: "utilities-terminal"

    Plasmoid.backgroundHints: {
        switch (cfg.backgroundMode) {
        case 1:
            return PlasmaCore.Types.TranslucentBackground;
        case 2:
            return PlasmaCore.Types.NoBackground;
        default:
            return PlasmaCore.Types.StandardBackground;
        }
    }

    // On the desktop the terminal itself is the widget. In a panel it collapses
    // to an icon that opens the terminal in a popup.
    preferredRepresentation: Plasmoid.formFactor === PlasmaCore.Types.Planar ? fullRepresentation : compactRepresentation

    // A panel that is wide enough shows the terminal itself as well. On the
    // desktop there is no such limit: a small widget stays a terminal.
    switchWidth: Plasmoid.formFactor === PlasmaCore.Types.Planar ? -1 : Kirigami.Units.gridUnit * 14
    switchHeight: Plasmoid.formFactor === PlasmaCore.Types.Planar ? -1 : Kirigami.Units.gridUnit * 8

    toolTipMainText: i18n("Terminal")
    toolTipSubText: Plasmoid.formFactor === PlasmaCore.Types.Planar ? "" : i18n("Click to open a terminal")

    // True while the terminal is shown by the widget itself, not in its popup.
    function shownInPlace() {
        return fullRepresentationItem !== null && fullRepresentationItem.parent === root;
    }

    function focusTerminal() {
        if (fullRepresentationItem && fullRepresentationItem.focusTerminal) {
            fullRepresentationItem.focusTerminal();
        }
    }

    // In a panel the terminal only becomes visible when the popup opens, so
    // that is when it should take the keyboard. A terminal shown in place
    // counts as expanded from the start; it must not take the keyboard from
    // another widget just because Plasma has loaded it.
    onExpandedChanged: {
        if (root.expanded && !shownInPlace()) {
            Qt.callLater(root.focusTerminal);
        }
    }

    // The widget's keyboard shortcut.
    Connections {
        target: Plasmoid
        function onActivated() {
            if (root.shownInPlace()) {
                Qt.callLater(root.focusTerminal);
            }
        }
    }

    compactRepresentation: Item {
        Kirigami.Icon {
            anchors.fill: parent
            source: Plasmoid.icon
            active: compactMouse.containsMouse || root.expanded
        }

        MouseArea {
            id: compactMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: root.expanded = !root.expanded
        }
    }

    // ------------------------------------------------------------------
    // Crash guard
    //
    // An engine that ends Plasma while the terminal loads would do so again at
    // every start, until systemd gives up and the desktop stays away. So each
    // widget notes that it is about to load the engine and takes the note back
    // once the terminal has run for a while. A note that is still there at the
    // next start means Plasma ended in between; after the second time in a row
    // no widget loads the engine until the user asks for it or install.sh has
    // installed a new one. Two times, because Plasma may have ended for a
    // reason of its own, and systemd allows three starts a minute.
    //
    // The notes are { widget id: { loading, ended, tried } }: whether the note
    // stands, how often in a row Plasma ended while it did, and when the user
    // asked for this load, if they did. Each widget counts only its own, since
    // the notes of the others may be from this start as well. The exception is
    // a load the user asked for before this widget existed: that was in an
    // earlier start, and the first widget to load must know how it ended.
    // QtCore is looked up here rather than imported: it is a package of its own
    // on some distributions, and without it the widget only lacks this guard.

    property var guardStore: null
    property bool guardStoreMissing: false
    // The widget id under which this widget has a note, or -1.
    property int engineNoted: -1
    readonly property double createdAt: Date.now()

    function engineNotes() {
        if (guardStore === null && !guardStoreMissing) {
            try {
                guardStore = Qt.createQmlObject("import QtCore\nSettings {\n    location: StandardPaths.writableLocation(StandardPaths.GenericDataLocation) + \"/plasma-terminal-widget/engine.ini\"\n}\n", root, "main.qml/guardStore");
            } catch (error) {
                guardStoreMissing = true;
            }
        }
        try {
            return JSON.parse(guardStore.value("loading", "{}")) || {};
        } catch (error) {
            return {};
        }
    }

    function saveEngineNotes(notes) {
        if (guardStore !== null) {
            guardStore.setValue("loading", JSON.stringify(notes));
            guardStore.sync();
        }
    }

    // False if the engine should be left alone. Otherwise the load is noted.
    function engineMayLoad() {
        const notes = engineNotes();
        for (const id in notes) {
            const note = notes[id];
            if (note.loading && (id === String(Plasmoid.id) ? engineNoted < 0 : note.tried < createdAt)) {
                note.loading = false;
                // If Plasma ends after the user has tried again, once is enough.
                note.ended = note.tried ? 2 : note.ended + 1;
                saveEngineNotes(notes);
            }
        }
        if (Object.values(notes).some(other => other.ended >= 2)) {
            return false;
        }
        if (engineNoted < 0) {
            engineNoted = Plasmoid.id;
            notes[Plasmoid.id] = Object.assign({ ended: 0 }, notes[Plasmoid.id], { loading: true });
            saveEngineNotes(notes);
        }
        settledTimer.restart();
        return true;
    }

    // The user wants to try once more.
    function allowEngine() {
        const notes = engineNotes();
        for (const id in notes) {
            notes[id].ended = 0;
        }
        notes[Plasmoid.id] = { loading: false, ended: 0, tried: Date.now() };
        saveEngineNotes(notes);
    }

    function engineSettled() {
        settledTimer.stop();
        if (engineNoted >= 0) {
            const notes = engineNotes();
            delete notes[engineNoted];
            engineNoted = -1;
            saveEngineNotes(notes);
        }
    }

    Timer {
        id: settledTimer
        interval: 10000
        onTriggered: root.engineSettled()
    }

    // Plasma quits in an orderly way, as at a logout, or the widget is removed.
    Component.onDestruction: engineSettled()
    Connections {
        target: Qt.application
        function onAboutToQuit() {
            root.engineSettled();
        }
    }

    // ------------------------------------------------------------------
    // Building the engine
    //
    // The buttons of the messages below open a terminal window that builds
    // the engine and installs both halves; see contents/code/build-engine.sh.
    // plasma5support is looked up for the same reason as in TerminalPane.qml.
    // Without it, or without a terminal program, the messages give the
    // command instead.

    property var builder: null
    property bool canBuild: true
    property bool building: false

    function prepareBuilder() {
        if (builder === null && canBuild) {
            try {
                builder = Qt.createQmlObject("import org.kde.plasma.plasma5support as P5Support\nP5Support.DataSource {\n    signal finished(int status)\n    engine: \"executable\"\n    onNewData: (source, data) => {\n        disconnectSource(source);\n        finished(data[\"exit code\"]);\n    }\n}\n", root, "main.qml/builder");
                builder.finished.connect(status => {
                    building = false;
                    canBuild = status !== 127;
                });
            } catch (error) {
                canBuild = false;
            }
        }
    }

    function buildEngine() {
        const script = decodeURIComponent(Qt.resolvedUrl("../code/build-engine.sh").toString().replace(/^file:\/\//, ""));
        building = true;
        builder.connectSource("bash '" + script.replace(/'/g, "'\\''") + "'");
    }

    // ------------------------------------------------------------------

    // The terminal item comes from a compiled QML module that has to sit on
    // Qt's own import path, which a widget archive cannot install by itself.
    // Loading the pane through a Loader keeps every failure of it legible: the
    // widget says what to do, instead of the whole plasmoid being replaced by
    // Plasma's generic "error loading QML file" box.
    fullRepresentation: Loader {
        id: paneLoader

        // The item a click on the widget gives the keyboard to.
        focus: true

        // Compiled here rather than by the Loader, so the error can be read.
        property Component paneComponent: null
        property string paneError: ""

        // "" while the terminal is shown, otherwise why it is not:
        //   missing   there is no engine
        //   unusable  the engine is installed but cannot be loaded, because it
        //             was built against libraries that have changed since
        //   crashed   the crash guard above keeps it from being loaded
        //   other     for example a file that an update added a moment ago:
        //             Plasma does not see new files in a widget's folder until
        //             it restarts
        property string problem: ""

        sourceComponent: paneComponent !== null && paneComponent.status === Component.Ready ? paneComponent : null

        Layout.minimumWidth: Kirigami.Units.gridUnit * 12
        Layout.minimumHeight: Kirigami.Units.gridUnit * 6
        Layout.preferredWidth: Kirigami.Units.gridUnit * 32
        Layout.preferredHeight: Kirigami.Units.gridUnit * 18

        function focusTerminal() {
            if (item && item.focusTerminal) {
                item.focusTerminal();
            }
        }

        function load() {
            if (!root.engineMayLoad()) {
                root.prepareBuilder();
                problem = "crashed";
                return;
            }
            problem = "";
            const component = Qt.createComponent(Qt.resolvedUrl("TerminalPane.qml"), Component.PreferSynchronous, paneLoader);
            if (component.status === Component.Error) {
                // No engine code has run.
                root.engineSettled();
                root.prepareBuilder();
                paneError = component.errorString();
                // The plugin's file name is in every error about an engine
                // that is installed but cannot be loaded, whatever the
                // language; the module's name alone means there is no engine.
                if (paneError.indexOf("plasmaterminalcoreplugin") >= 0) {
                    problem = "unusable";
                } else if (paneError.indexOf("io.github.cir0cuit.plasmaterminal.core") >= 0) {
                    problem = "missing";
                } else {
                    problem = "other";
                }
                if (problem !== "missing") {
                    console.warn(paneError);
                }
            }
            paneComponent = component;
        }

        Component.onCompleted: load()

        Connections {
            target: paneLoader.item
            ignoreUnknownSignals: true
            function onAttentionNeeded() {
                popupTimer.start();
            }
        }

        // The menu the user has just chosen from takes the focus with it when
        // it closes, and a popup that is open by then closes as well.
        Timer {
            id: popupTimer
            interval: 250
            onTriggered: root.expanded = true
        }

        // Scrolls in a widget too small for the message.
        Flickable {
            anchors.fill: parent
            visible: paneLoader.problem !== ""
            clip: true
            contentHeight: Math.max(height, message.implicitHeight)
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds

            PlasmaExtras.PlaceholderMessage {
                id: message
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 2

                iconName: paneLoader.height < Kirigami.Units.gridUnit * 20 ? "" : "utilities-terminal"
                text: {
                    switch (paneLoader.problem) {
                    case "missing":
                        return i18n("Terminal engine not installed");
                    case "unusable":
                        return i18n("The terminal engine has to be rebuilt");
                    case "crashed":
                        return i18n("The terminal is switched off");
                    default:
                        return i18n("The terminal could not be loaded");
                    }
                }
                explanation: {
                    const command = "\n\ngit pull && ./update.sh";
                    switch (paneLoader.problem) {
                    case "missing":
                        // Plasma keeps a failed import until it restarts, so a
                        // widget still says this after the engine has been
                        // installed.
                        return (root.canBuild
                            ? i18n("It is a small program part that has to be built on this computer once. This opens a terminal window that downloads the project, builds the engine and installs it. It takes a few minutes and asks for your password.")
                            : i18n("The terminal is drawn by a compiled QML module that has to be built and installed system-wide; a widget package cannot do that on its own. The project page on GitHub has the commands: install the build dependencies for your distribution, build and install, then restart Plasma."))
                            + " " + i18n("If you have installed it already, restarting Plasma is enough.");
                    case "unusable":
                        // git pull matters: if a library dropped something the
                        // engine uses, only a newer version of the engine builds.
                        return root.canBuild
                            ? i18n("It does not match the libraries on this system, usually because of a system upgrade. This opens a terminal window that builds it again. Your widgets keep their settings.")
                            : i18n("The installed engine does not match the libraries on this system, usually because of a system upgrade. Run this in your copy of the project, then restart Plasma:") + command;
                    case "crashed":
                        return root.canBuild
                            ? i18n("Plasma stopped twice while the terminal was loading, so it stays off to keep your desktop running. Rebuilding the terminal engine usually solves this.")
                            : i18n("Plasma stopped twice while the terminal was loading, so it stays off to keep your desktop running. Rebuilding the terminal engine usually solves this. Run this in your copy of the project, then restart Plasma:") + command;
                    default:
                        // The first error, without the folder each file name
                        // starts with.
                        return i18n("If the widget was updated a moment ago, restart Plasma.") + "\n\n" + paneLoader.paneError.split("\n")[0].replace(/file:\/\/\S*\//g, "");
                    }
                }

                helpfulAction: QQC2.Action {
                    enabled: paneLoader.problem !== "other"
                    icon.name: root.canBuild ? "run-build" : "internet-services"
                    text: {
                        if (!root.canBuild) {
                            return paneLoader.problem === "missing" ? i18n("Open the project page") : i18n("How to update");
                        }
                        if (root.building) {
                            return i18n("See the terminal window");
                        }
                        return paneLoader.problem === "missing" ? i18n("Install now") : i18n("Rebuild now");
                    }
                    onTriggered: {
                        if (root.building) {
                            return;
                        }
                        if (root.canBuild) {
                            root.buildEngine();
                        } else {
                            Qt.openUrlExternally("https://github.com/Cir0cuit/plasma-terminal-widget#" + (paneLoader.problem === "missing" ? "build-and-install" : "updating"));
                        }
                    }
                }

                PlasmaComponents.Button {
                    Layout.alignment: Qt.AlignHCenter
                    visible: paneLoader.problem === "crashed"
                    icon.name: "view-refresh"
                    text: i18n("Try again")
                    onClicked: {
                        root.allowEngine();
                        paneLoader.load();
                    }
                }
            }
        }
    }
}

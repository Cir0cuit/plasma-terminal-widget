// SPDX-License-Identifier: GPL-2.0-or-later
//
// The notice at the top of a settings page when the terminal engine is not
// installed, cannot be loaded, is kept from loading by the crash guard in
// main.qml, or is older than this package. It reaches the engine only through
// EngineInfo.qml, so the page around it still loads without one.

import QtQuick

import org.kde.kirigami as Kirigami

Kirigami.InlineMessage {
    id: status

    // What on this page works only once the engine is rebuilt, as a list of
    // { version, text }: the engine version that brings it, and sentences
    // that read correctly on their own. The notice shows the entries for
    // versions newer than the loaded engine, in the order given, so an engine
    // between two releases is told only what it lacks. List them oldest
    // first, and keep old entries: an engine that old can still be installed.
    property var outdatedNotes: []

    // The same for what waits for the rebuild outside the settings pages,
    // shown after the page's own entries.
    readonly property var commonNotes: [
        {
            version: "1.1.0",
            text: i18n("Other fixes, to how the terminal draws text and the cursor and how it handles input, wait for the rebuild as well.")
        },
        {
            version: "1.2.0",
            text: i18n("Search in the scrollback, opening links, emoji, more Nerd Font icons and combining accents wait for the rebuild, and so do fixes to drawing, selecting, resizing, keys, the mouse and ending a session. The rebuilt engine also lets the widget tell you when a system upgrade makes another rebuild necessary.")
        }
    ]

    // TerminalInfo, or null without an engine.
    readonly property var info: engineLoader.item ? engineLoader.item.info : null
    readonly property bool outdated: engineLoader.item ? engineLoader.item.outdated : false
    // Installed, but it cannot be loaded; main.qml tells the two apart the
    // same way.
    readonly property bool unusable: engineComponent !== null && engineComponent.status === Component.Error && engineComponent.errorString().indexOf("plasmaterminalcoreplugin") >= 0
    readonly property bool missing: engineComponent !== null && engineComponent.status === Component.Error && !unusable

    // Compiled here rather than by the Loader, so that a missing engine is
    // shown on the page instead of being logged as an error.
    readonly property Component engineComponent: crashed ? null : Qt.createComponent(Qt.resolvedUrl("EngineInfo.qml"), Component.PreferSynchronous, status)

    // The crash guard's notes, see main.qml. Only read here.
    readonly property bool crashed: {
        try {
            const store = Qt.createQmlObject("import QtCore\nSettings {\n    location: StandardPaths.writableLocation(StandardPaths.GenericDataLocation) + \"/plasma-terminal-widget/engine.ini\"\n}\n", status, "EngineStatus.qml/guardStore");
            const notes = JSON.parse(store.value("loading", "{}")) || {};
            store.destroy();
            return Object.values(notes).some(note => note.ended >= 2);
        } catch (error) {
            return false;
        }
    }

    // Opens a terminal window that builds the engine, as in main.qml.
    property var builder: null
    property bool canBuild: false
    property bool building: false

    function buildEngine() {
        const script = decodeURIComponent(Qt.resolvedUrl("../code/build-engine.sh").toString().replace(/^file:\/\//, ""));
        building = true;
        builder.connectSource("bash '" + script.replace(/'/g, "'\\''") + "'");
    }

    Component.onCompleted: {
        if (!needed) {
            return;
        }
        try {
            builder = Qt.createQmlObject("import org.kde.plasma.plasma5support as P5Support\nP5Support.DataSource {\n    signal finished(int status)\n    engine: \"executable\"\n    onNewData: (source, data) => {\n        disconnectSource(source);\n        finished(data[\"exit code\"]);\n    }\n}\n", status, "EngineStatus.qml/builder");
            builder.finished.connect(exitStatus => {
                building = false;
                canBuild = exitStatus !== 127;
            });
            canBuild = true;
        } catch (error) {
            console.warn("No button to build the engine:", error.message);
        }
    }

    readonly property bool needed: missing || unusable || crashed || outdated
    visible: needed
    type: missing || unusable || crashed ? Kirigami.MessageType.Error : Kirigami.MessageType.Warning
    // With the button, the text says what it does and gives the command second.
    text: {
        const byHand = canBuild ? i18n("By hand, run this in your copy of the project, then restart Plasma:") : i18n("Run this in your copy of the project, then restart Plasma:");
        const button = canBuild ? i18n("Rebuild now opens a terminal window that does it and asks for your password.") + " " : "";
        if (missing) {
            return i18n("Terminal engine not installed") + "\n" + (canBuild
                ? i18n("It is a small program part that has to be built on this computer once. Install now opens a terminal window that downloads the project, builds the engine and installs it. It takes a few minutes and asks for your password. The project page on GitHub has the commands to do it by hand.")
                : i18n("The terminal is drawn by a compiled QML module that has to be built and installed system-wide; a widget package cannot do that on its own. The project page on GitHub has the commands: install the build dependencies for your distribution, build and install, then restart Plasma."));
        }
        if (crashed) {
            return i18n("The terminal is switched off") + "\n" + i18n("Plasma stopped twice while the terminal was loading, so it stays off to keep your desktop running. Rebuilding the terminal engine usually solves this.") + " " + button + byHand + "\ngit pull && ./update.sh";
        }
        if (unusable) {
            return i18n("The terminal engine has to be rebuilt") + "\n" + i18n("The installed engine does not match the libraries on this system, usually because of a system upgrade.") + " " + button + byHand + "\ngit pull && ./update.sh";
        }
        if (outdated) {
            const engine = engineLoader.item;
            const notes = outdatedNotes.concat(commonNotes).filter(note => engine.lacks(note.version)).map(note => " " + note.text).join("");
            // The version is the one compiled into the plugin Plasma has
            // loaded. Plasma keeps that plugin until it restarts, so the
            // notice stays after update.sh has installed the new engine, and
            // its last line is for that case. The command gets a line of its
            // own. Within a sentence Qt can wrap it after the slash in
            // ./update.sh: <nobr> only keeps spaces from breaking, and a word
            // joiner would be copied along with the command.
            const update = canBuild
                ? i18n("Update now opens a terminal window that rebuilds it and asks for your password. By hand, run this in your copy of the project, and restart Plasma when it has finished:")
                : i18n("To rebuild it, run this in your copy of the project, and restart Plasma when it has finished:");
            return i18n("The terminal engine Plasma has loaded is version %1, older than this widget, which needs %2.", engine.installedVersion, engine.requiredVersion) + notes + " " + update + "\ngit pull && ./update.sh\n" + i18n("If you have rebuilt it since Plasma last started, restarting Plasma is enough: Plasma keeps the engine it loaded at startup.");
        }
        return "";
    }
    actions: [
        Kirigami.Action {
            visible: status.canBuild
            enabled: !status.building
            icon.name: "run-build"
            text: status.missing ? i18n("Install now") : status.outdated ? i18n("Update now") : i18n("Rebuild now")
            onTriggered: status.buildEngine()
        },
        Kirigami.Action {
            visible: status.missing
            icon.name: "internet-services"
            text: i18n("Open the project page")
            onTriggered: Qt.openUrlExternally("https://github.com/Cir0cuit/plasma-terminal-widget#build-and-install")
        },
        Kirigami.Action {
            visible: status.unusable || status.crashed || status.outdated
            icon.name: "internet-services"
            text: i18n("How to update")
            onTriggered: Qt.openUrlExternally("https://github.com/Cir0cuit/plasma-terminal-widget#updating")
        }
    ]

    Loader {
        id: engineLoader
        sourceComponent: status.engineComponent !== null && status.engineComponent.status === Component.Ready ? status.engineComponent : null
    }
}

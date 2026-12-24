// SPDX-License-Identifier: GPL-2.0-or-later
//
// install.sh runs this in pt-harness, without a window, before it installs an
// engine: load the module, lay out a terminal, run a shell in it to its end
// and take everything down again. Exit status 0 means that all of it worked.

import QtQuick

import io.github.cir0cuit.plasmaterminal.core as PT

Window {
    id: win

    width: 800
    height: 400
    visible: true

    Loader {
        id: terminal

        anchors.fill: parent
        sourceComponent: PT.TerminalView {
            id: view

            session: PT.TerminalSession {
                shellProgram: "/bin/sh"
                shellProgramArgs: ["-c", "echo selftest; sleep 1"]
                initialWorkingDirectory: "/"
                onFinished: done.start()
            }
            Component.onCompleted: session.start()
        }
    }

    Timer {
        id: done
        interval: 100
        onTriggered: {
            const laidOut = terminal.item.lines > 1 && terminal.item.columns > 1;
            const schemes = PT.TerminalInfo.colorSchemes().length;
            terminal.active = false;
            gone.result = laidOut && schemes > 0 ? 0 : 3;
            gone.start();
        }
    }

    // Late enough for the terminal to be deleted.
    Timer {
        id: gone
        property int result: 3
        interval: 300
        onTriggered: Qt.exit(result)
    }

    Timer {
        interval: 20000
        running: true
        onTriggered: {
            console.warn("the shell did not finish within 20 seconds");
            Qt.exit(4);
        }
    }
}

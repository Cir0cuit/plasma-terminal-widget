// SPDX-License-Identifier: GPL-2.0-or-later
//
// The emulation with one window and no display: feed it program output, look
// at the screen as text.

#pragma once

#include "Character.h"
#include "History.h"
#include "ScreenWindow.h"
#include "Vt102Emulation.h"

#include <QByteArray>
#include <QStringList>
#include <QTextCodec>

struct TerminalFixture {
    Konsole::Vt102Emulation emulation;
    Konsole::ScreenWindow *window = nullptr;

    TerminalFixture(int columns, int lines, int scrollback = 1000)
    {
        emulation.setKeyBindings(QString());
        emulation.setCodec(QTextCodec::codecForName("UTF-8"));
        if (scrollback > 0) {
            emulation.setHistory(Konsole::HistoryTypeBuffer(scrollback));
        }
        window = emulation.createWindow();
        resize(columns, lines);
    }

    void resize(int columns, int lines)
    {
        emulation.setImageSize(lines, columns);
        window->setWindowLines(lines);
    }

    void feed(const QByteArray &output)
    {
        emulation.receiveData(output.constData(), output.size());
        // Otherwise the window follows the output only after a short delay.
        QMetaObject::invokeMethod(&emulation, "showBulk");
    }

    // The rows in the window, without the blanks at their ends.
    QStringList rows()
    {
        const auto image = window->getImage();
        const int columns = window->windowColumns();
        QStringList result;
        for (int line = 0; line < window->windowLines(); ++line) {
            QString row;
            for (int column = 0; column < columns; ++column) {
                const QChar c = image[line * columns + column].character;
                if (!c.isNull()) {
                    row += c;
                }
            }
            while (row.endsWith(QLatin1Char(' '))) {
                row.chop(1);
            }
            result << row;
        }
        return result;
    }
};

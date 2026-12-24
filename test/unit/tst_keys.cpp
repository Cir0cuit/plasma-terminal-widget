// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the keys send. The codes are those of the terminfo entry
// xterm-256color, which the widget announces as TERM.

#include "terminalfixture.h"

#include <QKeyEvent>
#include <QtTest>

using namespace Konsole;

namespace
{
constexpr auto Shift = Qt::ShiftModifier;
constexpr auto Ctrl = Qt::ControlModifier;
constexpr auto Alt = Qt::AltModifier;

// A key that moves the view instead of sending something
const QByteArray scrolls = "(scroll)";
}

class TestKeys : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void keys_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QByteArray>("shell"); // at the prompt
        QTest::addColumn<QByteArray>("fullScreen"); // in a full-screen program
        const auto row = [](const char *name, int key, Qt::KeyboardModifiers modifiers, const QByteArray &shell, const QByteArray &fullScreen, const char *text = "") {
            QTest::newRow(name) << key << modifiers << QString::fromLatin1(text) << shell << fullScreen;
        };
        const auto both = [&row](const char *name, int key, Qt::KeyboardModifiers modifiers, const QByteArray &code, const char *text = "") {
            row(name, key, modifiers, code, code, text);
        };

        both("Backspace", Qt::Key_Backspace, {}, "\x7f", "\b");
        both("Shift+Backspace", Qt::Key_Backspace, Shift, "\x7f", "\b");
        both("Ctrl+Backspace", Qt::Key_Backspace, Ctrl, "\b", "\b");
        both("Alt+Backspace", Qt::Key_Backspace, Alt, "\x1b\x7f", "\b");
        both("Ctrl+H", Qt::Key_H, Ctrl, "\b", "\b");
    }
    void keys()
    {
        QFETCH(int, key);
        QFETCH(Qt::KeyboardModifiers, modifiers);
        QFETCH(QString, text);
        QFETCH(QByteArray, shell);
        QFETCH(QByteArray, fullScreen);

        TerminalFixture t(20, 4);
        QByteArray result;
        connect(&t.emulation, &Emulation::sendData, this, [&result](const char *data, int length) {
            result.append(data, length);
        });
        connect(&t.emulation, &Emulation::handleCommandFromKeyboard, this, [&result] {
            result += scrolls;
        });
        QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
        t.emulation.sendKeyEvent(&event, false);
        QCOMPARE(result, shell);

        // smcup and smkx, as such a program starts
        t.feed("\x1b[?1049h\x1b[?1h\x1b=");
        result.clear();
        t.emulation.sendKeyEvent(&event, false);
        QCOMPARE(result, fullScreen);
    }

    void eraseCharacterIsBackspace()
    {
        TerminalFixture t(20, 4);
        QCOMPARE(int(t.emulation.eraseChar()), 0x7f);
    }
};

QTEST_MAIN(TestKeys)
#include "tst_keys.moc"

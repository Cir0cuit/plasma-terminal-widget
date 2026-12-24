// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the keys send. The codes are those of the terminfo entry
// xterm-256color, which the widget announces as TERM.

#include "terminalfixture.h"

#include "Session.h"
#include "TerminalDisplay.h"

#include <QKeyEvent>
#include <QtTest>

using namespace Konsole;

namespace
{
constexpr auto Shift = Qt::ShiftModifier;
constexpr auto Ctrl = Qt::ControlModifier;
constexpr auto Alt = Qt::AltModifier;
constexpr auto KeyPad = Qt::KeypadModifier;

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
        const QByteArray nul(1, '\0');

        both("Backspace", Qt::Key_Backspace, {}, "\x7f", "\b");
        both("Shift+Backspace", Qt::Key_Backspace, Shift, "\x7f", "\b");
        both("Ctrl+Backspace", Qt::Key_Backspace, Ctrl, "\b", "\b");
        both("Alt+Backspace", Qt::Key_Backspace, Alt, "\x1b\x7f", "\b");
        both("Ctrl+H", Qt::Key_H, Ctrl, "\b", "\b");
        both("Delete", Qt::Key_Delete, {}, "\x1b[3~", "\x7f");
        both("Shift+Delete", Qt::Key_Delete, Shift, "\x1b[3;2~", "\x7f");

        both("Ctrl+Space", Qt::Key_Space, Ctrl, nul, " ");
        both("Ctrl+Alt+Space", Qt::Key_Space, Ctrl | Alt, "\x1b" + nul, " ");
        both("Ctrl+@", Qt::Key_At, Ctrl | Shift, nul);
        both("Space", Qt::Key_Space, {}, " ", " ");

        row("Up", Qt::Key_Up, {}, "\x1b[A", "\x1bOA");
        row("Left", Qt::Key_Left, {}, "\x1b[D", "\x1bOD");
        both("Ctrl+Left", Qt::Key_Left, Ctrl, "\x1b[1;5D");
        both("Alt+Up", Qt::Key_Up, Alt, "\x1b[1;3A");
        both("Shift+Left", Qt::Key_Left, Shift, "\x1b[1;2D");
        both("Shift+Right", Qt::Key_Right, Shift, "\x1b[1;2C");
        row("Shift+Up", Qt::Key_Up, Shift, scrolls, "\x1b[1;2A");
        row("Shift+Down", Qt::Key_Down, Shift, scrolls, "\x1b[1;2B");
        both("Ctrl+Shift+Up", Qt::Key_Up, Ctrl | Shift, "\x1b[1;6A");
        both("Ctrl+Shift+Down", Qt::Key_Down, Ctrl | Shift, "\x1b[1;6B");
        both("Ctrl+Shift+Left", Qt::Key_Left, Ctrl | Shift, "\x1b[1;6D");
        both("Ctrl+Shift+Right", Qt::Key_Right, Ctrl | Shift, "\x1b[1;6C");
        both("Alt+Shift+Up", Qt::Key_Up, Alt | Shift, "\x1b[1;4A");
        both("Alt+Shift+Down", Qt::Key_Down, Alt | Shift, "\x1b[1;4B");
        both("Alt+Shift+Left", Qt::Key_Left, Alt | Shift, "\x1b[1;4D");
        both("Alt+Shift+Right", Qt::Key_Right, Alt | Shift, "\x1b[1;4C");

        both("PgUp", Qt::Key_PageUp, {}, "\x1b[5~");
        both("PgDown", Qt::Key_PageDown, {}, "\x1b[6~");
        both("Ctrl+PgUp", Qt::Key_PageUp, Ctrl, "\x1b[5;5~");
        row("Shift+PgUp", Qt::Key_PageUp, Shift, scrolls, "\x1b[5;2~");
        row("Shift+PgDown", Qt::Key_PageDown, Shift, scrolls, "\x1b[6;2~");
        row("Ctrl+Shift+PgUp", Qt::Key_PageUp, Ctrl | Shift, scrolls, "\x1b[5;6~");
        row("Ctrl+Shift+PgDown", Qt::Key_PageDown, Ctrl | Shift, scrolls, "\x1b[6;6~");

        row("Home", Qt::Key_Home, {}, "\x1b[H", "\x1bOH");
        row("End", Qt::Key_End, {}, "\x1b[F", "\x1bOF");
        row("Shift+Home", Qt::Key_Home, Shift, scrolls, "\x1b[1;2H");
        row("Shift+End", Qt::Key_End, Shift, scrolls, "\x1b[1;2F");
        both("Ctrl+Home", Qt::Key_Home, Ctrl, "\x1b[1;5H");
        both("Insert", Qt::Key_Insert, {}, "\x1b[2~");

        both("F1", Qt::Key_F1, {}, "\x1bOP");
        both("F4", Qt::Key_F4, {}, "\x1bOS");
        both("Shift+F1", Qt::Key_F1, Shift, "\x1b[1;2P");
        both("Shift+F2", Qt::Key_F2, Shift, "\x1b[1;2Q");
        both("Shift+F3", Qt::Key_F3, Shift, "\x1b[1;2R");
        both("Shift+F4", Qt::Key_F4, Shift, "\x1b[1;2S");
        both("Ctrl+F1", Qt::Key_F1, Ctrl, "\x1b[1;5P");
        both("Alt+F4", Qt::Key_F4, Alt, "\x1b[1;3S");
        both("F5", Qt::Key_F5, {}, "\x1b[15~");
        both("Shift+F5", Qt::Key_F5, Shift, "\x1b[15;2~");

        both("Tab", Qt::Key_Tab, {}, "\t", "\t");
        both("Ctrl+Tab", Qt::Key_Tab, Ctrl, "\t", "\t");
        both("Shift+Tab", Qt::Key_Backtab, Shift, "\x1b[Z");
        both("Return", Qt::Key_Return, {}, "\r", "\r");
        both("keypad Enter", Qt::Key_Enter, KeyPad, "\r", "\r");
        both("Escape", Qt::Key_Escape, {}, "\x1b", "\x1b");
        both("Ctrl+C", Qt::Key_C, Ctrl, "\x03", "\x03");
        both("Alt+B", Qt::Key_B, Alt, "\x1b" "b", "b");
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

    // To the program and back: NUL bytes arrive, and the answers to queries
    // are those of the view.
    void reachTheProgram()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TerminalDisplay view;
        Session session;
        session.setKeyBindings(QString());
        session.setView(&view);
        std::array<ColorEntry, TABLE_COLORS> colors;
        colors.fill(ColorEntry(QColor(1, 2, 3), false));
        colors[DEFAULT_FORE_COLOR].color = QColor(0x11, 0x22, 0x33);
        colors[DEFAULT_BACK_COLOR].color = QColor(0xfd, 0xf6, 0xe3);
        view.setColorTable(std::move(colors));
        session.setProgram(QStringLiteral("/bin/sh"));
        session.setInitialWorkingDirectory(dir.path());
        session.setEnvironment({QStringLiteral("TERM=xterm-256color")});
        session.setArguments({QStringLiteral("-c"),
                              QStringLiteral("stty -a > stty; stty raw -echo; printf '\\033]10;?\\033\\\\\\033]11;?\\a\\033]12;?\\a\\033[c'; "
                                             "head -c 80 > answers; echo > ready; head -c 3 > keys; echo > done")});
        session.run();
        QTRY_VERIFY(QFile::exists(dir.filePath(QStringLiteral("ready"))));

        QKeyEvent a(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Ctrl, QStringLiteral(" "));
        session.sendKeyEvent(&a);
        session.sendKeyEvent(&space);
        session.sendKeyEvent(&a);
        QTRY_VERIFY(QFile::exists(dir.filePath(QStringLiteral("done"))));

        const auto read = [&dir](const char *name) {
            QFile file(dir.filePath(QLatin1String(name)));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QCOMPARE(read("keys"), QByteArray("a\0a", 3));
        QCOMPARE(read("answers"),
                 QByteArray("\x1b]10;rgb:1111/2222/3333\x1b\\\x1b]11;rgb:fdfd/f6f6/e3e3\a\x1b]12;rgb:1111/2222/3333\a\x1b[?1;2c"));
        QVERIFY2(read("stty").contains("erase = ^?;"), read("stty").constData());
    }

    // A program that asks again and again and reads nothing: the answers must
    // not pile up in this process. What the user types is kept.
    void unreadAnswers()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TerminalDisplay view;
        Session session;
        session.setKeyBindings(QString());
        session.setView(&view);
        session.setProgram(QStringLiteral("/bin/sh"));
        session.setInitialWorkingDirectory(dir.path());
        session.setEnvironment({QStringLiteral("TERM=xterm-256color")});
        session.setArguments({QStringLiteral("-c"),
                              QStringLiteral("stty raw -echo; yes \"$(printf '\\033[c')\" | head -c 1000000; echo > asked; "
                                             "while ! [ -e typed ]; do sleep 0.05; done; sed /E/q > received; echo > done")});
        session.run();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir.filePath(QStringLiteral("asked"))), 20000);
        QTest::qWait(200); // for the last of the questions

        session.sendText(QString(200000, QLatin1Char('x')) + QLatin1String("E\n"));
        QFile typed(dir.filePath(QStringLiteral("typed")));
        QVERIFY(typed.open(QIODevice::WriteOnly));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir.filePath(QStringLiteral("done"))), 20000);

        QFile file(dir.filePath(QStringLiteral("received")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray received = file.readAll();
        const QByteArray answer("\x1b[?1;2c");
        const qsizetype answers = received.count(answer);
        QVERIFY(answers > 100);
        QVERIFY2(answers * answer.size() < 100000, qPrintable(QString::number(answers)));
        QCOMPARE(received.count('x'), 200000);
        // and no answer is cut off
        QCOMPARE(received.size(), answers * answer.size() + 200002);
    }
};

QTEST_MAIN(TestKeys)
#include "tst_keys.moc"

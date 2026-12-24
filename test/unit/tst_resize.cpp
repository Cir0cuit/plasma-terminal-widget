// SPDX-License-Identifier: GPL-2.0-or-later
//
// Resizing the terminal: no line of output may get lost, move below newer
// output or come back, whatever is on the screen at that moment.

#include "terminalfixture.h"

#include "Screen.h"
#include "TerminalCharacterDecoder.h"

#include <QRandomGenerator>
#include <QTextStream>
#include <QtTest>

class TestResize : public QObject
{
    Q_OBJECT

private:
    static void setScrollback(TerminalFixture &t, int lines)
    {
        if (lines < 0) {
            t.emulation.setHistory(Konsole::HistoryTypeFile());
        } else {
            t.emulation.setHistory(Konsole::HistoryTypeBuffer(lines));
        }
    }

    // Scrollback and screen; a wrapped line is one line here.
    static QStringList text(TerminalFixture &t)
    {
        QString result;
        QTextStream stream(&result);
        Konsole::PlainTextDecoder decoder;
        decoder.begin(&stream);
        t.window->screen()->writeLinesToStream(&decoder, 0, t.window->lineCount() - 1);
        decoder.end();
        QStringList lines = result.split(QLatin1Char('\n'));
        for (QString &line : lines) {
            while (line.endsWith(QLatin1Char(' '))) {
                line.chop(1);
            }
        }
        while (!lines.isEmpty() && lines.last().isEmpty()) {
            lines.removeLast();
        }
        return lines;
    }

    static QStringList numberedLines(int count, int length)
    {
        QStringList lines;
        for (int i = 1; i <= count; ++i) {
            lines << QStringLiteral("line%1-").arg(i).leftJustified(length - 4, QLatin1Char('x')) + QStringLiteral("-end");
        }
        return lines;
    }

    // Output of a command, and the prompt after it
    static QStringList fill(TerminalFixture &t, int count, int length)
    {
        QStringList lines = numberedLines(count, length);
        lines << QStringLiteral("$");
        t.feed(lines.join(QStringLiteral("\r\n")).toUtf8() + ' ');
        return lines;
    }

    static int cursorRow(TerminalFixture &t)
    {
        return t.window->cursorPosition().y();
    }

private Q_SLOTS:
    void keepsLines_data()
    {
        QTest::addColumn<QSize>("before");
        QTest::addColumn<QSize>("after");
        QTest::addColumn<int>("length");
        QTest::addColumn<int>("scrollback");
        QTest::newRow("60x12 to 30x12") << QSize(60, 12) << QSize(30, 12) << 50 << 1000;
        QTest::newRow("100x24 to 80x24") << QSize(100, 24) << QSize(80, 24) << 95 << 1000;
        QTest::newRow("100x24 to 60x24") << QSize(100, 24) << QSize(60, 24) << 95 << 1000;
        QTest::newRow("100x24 to 82x19") << QSize(100, 24) << QSize(82, 19) << 95 << 1000;
        QTest::newRow("60x12 to 90x6") << QSize(60, 12) << QSize(90, 6) << 80 << 1000;
        QTest::newRow("60x12 to 1x1") << QSize(60, 12) << QSize(1, 1) << 50 << 10000;
        QTest::newRow("unlimited") << QSize(60, 12) << QSize(30, 6) << 50 << -1;
    }
    void keepsLines()
    {
        QFETCH(QSize, before);
        QFETCH(QSize, after);
        QFETCH(int, length);
        QFETCH(int, scrollback);
        TerminalFixture t(before.width(), before.height());
        setScrollback(t, scrollback);
        const QStringList lines = fill(t, 40, length);
        QCOMPARE(text(t), lines);
        t.resize(after.width(), after.height());
        if (scrollback >= 0) { // unlimited scrollback only hides the ends
            QCOMPARE(text(t), lines);
        }
        QCOMPARE(cursorRow(t), after.height() - 1);
        t.resize(before.width(), before.height());
        QCOMPARE(text(t), lines);
    }

    void keepsNewestLinesWithoutScrollback()
    {
        TerminalFixture t(60, 12);
        setScrollback(t, 0);
        const QStringList lines = fill(t, 40, 50);
        t.resize(30, 12);
        const QStringList left = text(t);
        QCOMPARE(left.size(), 7); // the prompt, five lines and the end of one
        QCOMPARE(left.mid(1), lines.mid(lines.size() - 6));
    }

    // Making the terminal wider and shorter in one step wrote past the end of
    // the list of lines.
    void survivesRandomSizes_data()
    {
        QTest::addColumn<int>("scrollback");
        QTest::newRow("no scrollback") << 0;
        QTest::newRow("3 lines") << 3;
        QTest::newRow("50 lines") << 50;
        QTest::newRow("5000 lines") << 5000;
        QTest::newRow("unlimited") << -1;
    }
    void survivesRandomSizes()
    {
        QFETCH(int, scrollback);
        for (quint32 seed = 1; seed <= 15; ++seed) {
            QRandomGenerator random(seed);
            TerminalFixture t(80, 24);
            setScrollback(t, scrollback);
            for (int step = 0; step < 40; ++step) {
                t.feed(numberedLines(random.bounded(1, 12), random.bounded(8, 200)).join(QStringLiteral("\r\n")).toUtf8() + "\r\n$ ");
                if (random.bounded(6) == 0) {
                    t.feed("\x1b[2;" + QByteArray::number(random.bounded(3, 20)) + "r");
                }
                t.resize(random.bounded(1, 160), random.bounded(1, 50));
                t.window->getImage();
                QVERIFY(cursorRow(t) >= 0 && cursorRow(t) < t.window->windowLines());
            }
        }
    }

    // The shell's screen while less, man, htop, nano or vim is open. ncurses
    // programs set the margins, which moves the cursor of both screens.
    void keepsShellBehindFullScreenProgram_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<QByteArray>("start");
        QTest::addColumn<QByteArray>("end");
        QTest::addColumn<int>("scrollback");
        const QByteArray less("\x1b[?1049h\x1b[?1h\x1b=text");
        const QByteArray lessEnd("\x1b[?1l\x1b>\x1b[?1049l");
        const QByteArray htop("\x1b[?1049h\x1b[1;24r\x1b[4lbar");
        const QByteArray old("\x1b" "7\x1b[?47htext");
        const QByteArray oldEnd("\x1b[?47l\x1b" "8");
        const QByteArray unsaved("\x1b[?47htext");
        const QByteArray unsavedEnd("\x1b[?47l");
        for (int scrollback : {1000, -1}) {
            const QByteArray name = scrollback < 0 ? "unlimited, " : "";
            for (QSize size : {QSize(80, 34), QSize(80, 16), QSize(100, 30), QSize(64, 19), QSize(30, 40), QSize(120, 5)}) {
                const QByteArray to = QByteArray::number(size.width()) + 'x' + QByteArray::number(size.height());
                QTest::addRow("%sless, %s", name.constData(), to.constData()) << size << less << lessEnd << scrollback;
                QTest::addRow("%shtop, %s", name.constData(), to.constData()) << size << htop << lessEnd << scrollback;
                QTest::addRow("%s47, %s", name.constData(), to.constData()) << size << old << oldEnd << scrollback;
                QTest::addRow("%s47 unsaved, %s", name.constData(), to.constData()) << size << unsaved << unsavedEnd << scrollback;
            }
        }
    }
    void keepsShellBehindFullScreenProgram()
    {
        QFETCH(QSize, size);
        QFETCH(QByteArray, start);
        QFETCH(QByteArray, end);
        QFETCH(int, scrollback);
        for (bool back : {false, true}) {
            TerminalFixture t(80, 24);
            setScrollback(t, scrollback);
            QStringList lines = fill(t, 60, scrollback < 0 ? 20 : 40);
            t.feed("program\r\n" + start);
            t.resize(size.width(), size.height());
            t.feed("\x1b[H\x1b[J\x1b[2;5Hredrawn");
            if (back) {
                t.resize(80, 24);
            }
            t.feed(end + "$ echo\r\nAFTER\r\n$ ");
            lines.last() += QStringLiteral(" program");
            lines << QStringLiteral("$ echo") << QStringLiteral("AFTER") << QStringLiteral("$");
            QCOMPARE(text(t), lines);
        }
    }

    // A few lines at the top of the screen stay there.
    void keepsShortScreenBehindFullScreenProgram()
    {
        TerminalFixture t(80, 24);
        const QStringList lines = fill(t, 3, 40);
        t.feed("\r\n\x1b[?1049h\x1b[1;24r");
        t.resize(80, 34);
        t.resize(80, 10);
        t.feed("\x1b[?1049lAFTER");
        QCOMPARE(text(t), lines + QStringList{QStringLiteral("AFTER")});
        QCOMPARE(cursorRow(t), 4);
    }

    void doesNotBringBackAnOldLine_data()
    {
        QTest::addColumn<int>("scrollback");
        QTest::newRow("limited") << 1000;
        QTest::newRow("unlimited") << -1;
    }
    void doesNotBringBackAnOldLine()
    {
        QFETCH(int, scrollback);
        TerminalFixture t(40, 24);
        setScrollback(t, scrollback);
        for (int row = 1; row <= 24; ++row) {
            t.feed("\x1b[" + QByteArray::number(row) + ";1H|" + QByteArray::number(row));
        }
        t.feed("\x1b[3;1H");
        t.resize(40, 12);
        for (int row = 1; row <= 12; ++row) {
            t.feed("\x1b[" + QByteArray::number(row) + ";1H\x1b[K");
        }
        t.feed("\x1b[3;1H");
        t.resize(40, 24);
        QCOMPARE(t.rows().join(QString()), QString());
    }

    // ESC[1K in the last column also writes to the row below the screen.
    void doesNotShowTheSpareRow()
    {
        TerminalFixture t(10, 4);
        t.feed("\x1b[44m\x1b[4;10Hx\x1b[1K\x1b[0m\x1b[H");
        t.resize(10, 6);
        QCOMPARE(t.window->getImage()[4 * 10].backgroundColor, Konsole::Character().backgroundColor);
    }

    void rewrapsAtWholeCharacters()
    {
        TerminalFixture t(20, 6);
        const QString line = QStringLiteral("a") + QString(12, QChar(0x4e2d)) + QStringLiteral("z");
        t.feed((line + QStringLiteral("\r\n1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n") + line + QStringLiteral("\r\n$")).toUtf8());
        const QStringList lines = text(t);
        QCOMPARE(lines.first(), line);
        for (int columns : {12, 11, 5, 4, 3, 2, 1, 7, 20, 40}) {
            t.resize(columns, 6);
            QCOMPARE(text(t), lines);
            const auto image = t.window->getImage();
            for (int row = 0; row < 6 && columns > 1; ++row) {
                QVERIFY2(!image[row * columns].character.isNull(), qPrintable(QStringLiteral("%1 columns, row %2").arg(columns).arg(row)));
            }
        }
    }

    // A character of two cells has no place in one column.
    void survivesWideCharacterInOneColumn()
    {
        TerminalFixture t(1, 3);
        t.feed("a\u4e2d" "b\x1b[?7l\u4e2d" "c");
        t.window->getImage();
        t.resize(10, 3);
        QCOMPARE(t.rows().first(), QStringLiteral("ac"));
    }

    // Each request made the view set its own size again at once, after it had
    // taken up to 20 GB or thrown away most of the scrollback.
    void ignoresSizeRequests()
    {
        TerminalFixture t(80, 24);
        QStringList lines = fill(t, 60, 70);
        t.feed("\x1b[8;200;200t\x1b[8;24;1t\x1b[8;1;200t");
        QCOMPARE(t.emulation.imageSize(), QSize(80, 24));
        QCOMPARE(text(t), lines);
        // the 132 column switch clears the screen, once it is allowed
        t.feed("\x1b[?3h");
        QCOMPARE(text(t), lines);
        t.feed("\x1b[?40h\x1b[?3h");
        QCOMPARE(t.emulation.imageSize(), QSize(80, 24));
        QCOMPARE(t.rows().join(QString()), QString());
        QCOMPARE(t.window->cursorPosition(), QPoint(0, 0));
        t.feed("text\x1b[?3l");
        QCOMPARE(t.rows().join(QString()), QString());
        lines << QStringLiteral("text");
        QCOMPARE(text(t), lines);
    }
};

QTEST_MAIN(TestResize)
#include "tst_resize.moc"

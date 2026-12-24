// SPDX-License-Identifier: GPL-2.0-or-later
//
// What control sequences do to the cells of the screen and the scrollback, and
// what a selection copies.

#include "terminalfixture.h"

#include "Screen.h"

#include <QtTest>

#ifdef __GLIBC__
#include <malloc.h>
#endif

using namespace Konsole;

class TestScreen : public QObject
{
    Q_OBJECT

private:
    // The cells of a row, '#' for each with a blue background
    static QString blueCells(TerminalFixture &t, int row)
    {
        const auto image = t.window->getImage();
        QString result;
        for (int column = 0; column < t.window->windowColumns(); ++column) {
            const bool blue = image[row * t.window->windowColumns() + column].backgroundColor == CharacterColor(COLOR_SPACE_SYSTEM, 4);
            result += QLatin1Char(blue ? '#' : '.');
        }
        return result;
    }

    static QString select(TerminalFixture &t, QPoint from, QPoint to, bool block = false)
    {
        Screen *screen = t.window->screen();
        screen->setSelectionStart(from.x(), from.y(), block);
        screen->setSelectionEnd(to.x(), to.y());
        return screen->selectedText(true);
    }

    static int scrollback(TerminalFixture &t)
    {
        return t.window->screen()->getHistLines();
    }

private Q_SLOTS:
    void deletedCellsTakeTheBackground()
    {
        TerminalFixture t(10, 2);
        // the freed cells are at the edge of the screen, not of the text
        t.feed("abcdef\x1b[2G\x1b[44m\x1b[3P");
        QCOMPARE(t.rows().first(), QStringLiteral("aef"));
        QCOMPARE(blueCells(t, 0), QStringLiteral(".......###"));
        t.feed("\x1b[99P");
        QCOMPARE(t.rows().first(), QStringLiteral("a"));
        QCOMPARE(blueCells(t, 0), QStringLiteral(".#########"));
        t.feed("\x1b[0m\r\nab\x1b[6G\x1b[44m\x1b[2P");
        QCOMPARE(blueCells(t, 1), QStringLiteral("........##"));
        t.feed("\x1b[0m\x1b[1G\x1b[9P");
        QCOMPARE(blueCells(t, 1), QStringLiteral("#........."));
    }

    void insertedCellsTakeTheBackground()
    {
        TerminalFixture t(10, 1);
        t.feed("abcdef\x1b[2G\x1b[44m\x1b[3@");
        QCOMPARE(t.rows().first(), QStringLiteral("a   bcdef"));
        QCOMPARE(blueCells(t, 0), QStringLiteral(".###......"));
        t.feed("\x1b[9G\x1b[4096@");
        QCOMPARE(t.rows().first(), QStringLiteral("a   bcde"));
        QCOMPARE(blueCells(t, 0), QStringLiteral(".###....##"));
    }

    void clearingAddsOnlyTextToTheScrollback()
    {
        TerminalFixture t(80, 24);
        t.feed("$ echo one\r\none\r\n$ ");
        for (int i = 0; i < 3; ++i) {
            t.feed("\x1b[H\x1b[2J$ ");
        }
        QCOMPARE(scrollback(t), 5);
        QCOMPARE(select(t, {0, 0}, {0, 2}), QStringLiteral("$ echo one\none\n$"));
        QCOMPARE(t.rows().first(), QStringLiteral("$"));

        // colours without text add nothing
        t.feed("\x1b[H\x1b[2J\x1b[44m\x1b[2J\x1b[2J\x1b[0m\x1b[2J");
        QCOMPARE(scrollback(t), 6);
    }

    void clearingKeepsAFullScreen()
    {
        TerminalFixture t(20, 24);
        for (int i = 1; i <= 24; ++i) {
            t.feed("\x1b[" + QByteArray::number(i) + "H" + QByteArray::number(i));
        }
        t.feed("\x1b[2;5r\x1b[2J");
        QCOMPARE(scrollback(t), 24);
        QCOMPARE(select(t, {0, 0}, {1, 0}), QStringLiteral("1\n"));
        QCOMPARE(select(t, {0, 23}, {1, 23}), QStringLiteral("24"));
        // the margins are still set
        t.feed("\x1b[1;1Ha\x1b[2;1Hb\x1b[5;1Hc\r\nd");
        QCOMPARE(t.rows().mid(0, 6), QStringList({QStringLiteral("a"), QString(), QString(), QStringLiteral("c"), QStringLiteral("d"), QString()}));
    }

    // Text after a clear is no continuation of a wrapped line before it.
    void clearingEndsAWrappedLine()
    {
        TerminalFixture t(10, 4);
        t.feed("0123456789 \x1b[H\x1b[2Jnew");
        QCOMPARE(scrollback(t), 1);
        t.resize(20, 4);
        QCOMPARE(t.rows().first(), QStringLiteral("new"));
        QCOMPARE(scrollback(t), 1);
    }

    void insertsAndDeletesLinesUpToTheMargin_data()
    {
        QTest::addColumn<QByteArray>("sequence");
        QTest::addColumn<QString>("expected");
        QTest::newRow("insert on the last row") << QByteArray("\x1b[8;5H\x1b[L") << QStringLiteral("ABCDEFG-");
        QTest::newRow("insert the rest") << QByteArray("\x1b[6;5H\x1b[3L") << QStringLiteral("ABCDE---");
        QTest::newRow("insert more") << QByteArray("\x1b[6;5H\x1b[99L") << QStringLiteral("ABCDE---");
        QTest::newRow("insert less") << QByteArray("\x1b[6;5H\x1b[2L") << QStringLiteral("ABCDE--F");
        QTest::newRow("scroll down 1") << QByteArray("\x1b[T") << QStringLiteral("-ABCDEFG");
        QTest::newRow("scroll down 8") << QByteArray("\x1b[8T") << QStringLiteral("--------");
        QTest::newRow("scroll down 99") << QByteArray("\x1b[99T") << QStringLiteral("--------");
        QTest::newRow("delete the rest") << QByteArray("\x1b[6;5H\x1b[3M") << QStringLiteral("ABCDE---");
        QTest::newRow("insert above the region") << QByteArray("\x1b[4;6r\x1b[2;1H\x1b[L") << QStringLiteral("ABCDEFGH");
        QTest::newRow("delete above the region") << QByteArray("\x1b[4;6r\x1b[2;1H\x1b[M") << QStringLiteral("ABCDEFGH");
        QTest::newRow("insert below the region") << QByteArray("\x1b[4;6r\x1b[7;1H\x1b[L") << QStringLiteral("ABCDEFGH");
        QTest::newRow("insert in the region") << QByteArray("\x1b[4;6r\x1b[6;1H\x1b[L") << QStringLiteral("ABCDE-GH");
    }
    void insertsAndDeletesLinesUpToTheMargin()
    {
        QFETCH(QByteArray, sequence);
        QFETCH(QString, expected);
        TerminalFixture t(10, 8);
        t.feed("A\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG\r\nH" + sequence);
        QString result;
        for (const QString &row : t.rows()) {
            result += row.isEmpty() ? QStringLiteral("-") : row;
        }
        QCOMPARE(result, expected);
    }

    void movesToTheNextAndPreviousLines()
    {
        TerminalFixture t(10, 6);
        t.feed("a\x1b[3Eb\x1b[2Fc\x1b[E d\x1b[99E.e\x1b[99Ff");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("f"), QStringLiteral("c"), QStringLiteral(" d"), QStringLiteral("b"), QString(), QStringLiteral(".e")}));
    }

    // A few bytes must not write millions of characters.
    void repeatsAtMostOneRow()
    {
        TerminalFixture t(10, 4);
        t.feed("ab\x1b[3b\x1b[b");
        QCOMPARE(t.rows().first(), QStringLiteral("abbbbb"));
        t.feed("\r\n\x1b[J\x1b[Hx" + QByteArray("\x1b[40959b").repeated(2));
        QCOMPARE(t.rows(), QStringList({QStringLiteral("xxxxxxxxxx"), QStringLiteral("xxxxxxxxxx"), QStringLiteral("x"), QString()}));
        QCOMPARE(scrollback(t), 0);
    }

    void keepsEveryLineItScrollsUp()
    {
        TerminalFixture t(10, 5);
        t.feed("one\r\ntwo\r\nthree\x1b[3S");
        QCOMPARE(scrollback(t), 3);
        QCOMPARE(select(t, {0, 0}, {4, 2}), QStringLiteral("one\ntwo\nthree"));
        t.feed("\x1b[99S");
        QCOMPARE(scrollback(t), 8);
        // a region that starts further down has no scrollback
        t.feed("\x1b[2;4r\x1b[2S");
        QCOMPARE(scrollback(t), 8);
    }

    void scrollbackHoldsNoSpareMemory()
    {
#if defined(__GLIBC__) && __GLIBC_PREREQ(2, 33)
        HistoryScrollBuffer history(2000);
        const auto before = mallinfo2().uordblks;
        for (int i = 0; i < 2000; ++i) {
            QVector<Character> line;
            line.reserve(200);
            line.resize(100);
            history.addCellsVector(line);
            history.addLine(false);
        }
        const auto used = mallinfo2().uordblks - before;
        QVERIFY2(used < 2000 * 150 * sizeof(Character), qPrintable(QString::number(used)));
        QCOMPARE(history.getLineLen(1999), 100);
#else
        QSKIP("needs mallinfo2()");
#endif
    }

    void keepsAllAttributes()
    {
        TerminalFixture t(20, 2);
        t.feed("\x1b[9ma\x1b[29;8mb\x1b[28;53mc\x1b[55md\x1b[1;9m\x1b" "7\x1b[0me\x1b" "8f");
        const auto image = t.window->getImage();
        QCOMPARE(int(image[0].rendition), int(RE_STRIKEOUT));
        QCOMPARE(int(image[1].rendition), int(RE_CONCEAL));
        QCOMPARE(int(image[2].rendition), int(RE_OVERLINE));
        QCOMPARE(int(image[3].rendition), 0);
        QCOMPARE(int(image[4].rendition), RE_BOLD | RE_STRIKEOUT);
        QCOMPARE(int(sizeof(Character)), 12);
        // and in the scrollback
        t.feed("\r\n\r\n\r\n");
        t.window->scrollTo(0);
        QCOMPARE(int(t.window->getImage()[0].rendition), int(RE_STRIKEOUT));
    }

    void copiesWideCharactersWhole()
    {
        const QString text = QStringLiteral("ab\u4e2d\u6587\u5b57" "cd");
        TerminalFixture t(20, 2);
        t.feed(text.toUtf8());
        for (bool scrolled : {false, true}) {
            if (scrolled) {
                t.feed("\r\n\r\n");
            }
            // cells: a b 2 2 4 4 6 6 c d
            QCOMPARE(select(t, {0, 0}, {9, 0}), text);
            QCOMPARE(select(t, {3, 0}, {7, 0}), QStringLiteral("\u4e2d\u6587\u5b57"));
            QCOMPARE(select(t, {5, 0}, {6, 0}), QStringLiteral("\u6587\u5b57"));
            QVERIFY(t.window->screen()->isSelected(4, 0));
            QVERIFY(t.window->screen()->isSelected(7, 0));
            QCOMPARE(select(t, {5, 0}, {2, 0}), QStringLiteral("\u4e2d\u6587"));
            QCOMPARE(select(t, {4, 0}, {4, 0}), QStringLiteral("\u6587"));
            QCOMPARE(select(t, {3, 0}, {5, 0}, true), QStringLiteral("\u6587"));
        }
    }

    // Half of a character of two cells cannot stay: what overwrites, erases or
    // moves one half leaves a blank in place of the other.
    void halfAWideCharacterBecomesABlank_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QString>("row");
        // cells: 0 0 1 1 b
        const QByteArray text = "\u4e2d\u6587" "b";
        QTest::newRow("write over the first half") << text + "\ra" << QStringLiteral("a \u6587" "b");
        QTest::newRow("write over the second half") << text + "\x1b[2Ga" << QStringLiteral(" a\u6587" "b");
        QTest::newRow("write over two halves") << text + "\x1b[2G\u5b57" << QStringLiteral(" \u5b57 b");
        QTest::newRow("erase the first half") << text + "\x1b[1G\x1b[X" << QStringLiteral("  \u6587" "b");
        QTest::newRow("erase the second half") << text + "\x1b[2G\x1b[X" << QStringLiteral("  \u6587" "b");
        QTest::newRow("erase two halves") << text + "\x1b[2G\x1b[2X" << QStringLiteral("    b");
        QTest::newRow("erase to the start") << text + "\x1b[3G\x1b[1K" << QStringLiteral("    b");
        QTest::newRow("erase to the end") << text + "\x1b[4G\x1b[K" << QStringLiteral("\u4e2d");
        QTest::newRow("erase to the end in color") << text + "\x1b[4G\x1b[44m\x1b[K" << QStringLiteral("\u4e2d");
        QTest::newRow("delete the first half") << text + "\x1b[1G\x1b[P" << QStringLiteral(" \u6587" "b");
        QTest::newRow("delete the second half") << text + "\x1b[2G\x1b[P" << QStringLiteral(" \u6587" "b");
        QTest::newRow("delete two halves") << text + "\x1b[2G\x1b[2P" << QStringLiteral("  b");
        QTest::newRow("insert between") << text + "\x1b[2G\x1b[@" << QStringLiteral("   \u6587" "b");
        QTest::newRow("push over the edge") << QByteArray("abcd\u4e2d\x1b[1G\x1b[@") << QStringLiteral(" abcd");
        QTest::newRow("insert mode") << QByteArray("abcd\u4e2d\x1b[1G\x1b[4hx\x1b[4l") << QStringLiteral("xabcd");
    }
    void halfAWideCharacterBecomesABlank()
    {
        QFETCH(QByteArray, output);
        QFETCH(QString, row);
        TerminalFixture t(6, 2);
        t.feed(output);
        QCOMPARE(t.rows().first(), row);
        // each second half follows a first one
        const auto image = t.window->getImage();
        for (int column = 0; column < 6; ++column) {
            if (image[column].character.isNull()) {
                QVERIFY(column > 0 && image[column - 1].character.unicode() >= 0x1100);
            }
        }
        QCOMPARE(select(t, {0, 0}, {5, 0}).trimmed(), row.trimmed());
    }

    void draggingBackKeepsTheFirstCharacter()
    {
        TerminalFixture t(20, 2);
        t.feed("ab\u4e2d\u6587\u5b57" "cd");
        Screen *screen = t.window->screen();
        screen->setSelectionStart(5, 0, false);
        screen->setSelectionEnd(8, 0);
        QCOMPARE(screen->selectedText(true), QStringLiteral("\u6587\u5b57" "c"));
        screen->setSelectionEnd(1, 0);
        QCOMPARE(screen->selectedText(true), QStringLiteral("b\u4e2d\u6587"));
        screen->setSelectionEnd(8, 0);
        QCOMPARE(screen->selectedText(true), QStringLiteral("\u6587\u5b57" "c"));
        // the start moves with the text when the screen scrolls
        t.feed("\r\n\r\n");
        screen->setSelectionEnd(1, 0);
        QCOMPARE(screen->selectedText(true), QStringLiteral("b\u4e2d\u6587"));
    }

    void copiesTheSameFromScreenAndScrollback_data()
    {
        QTest::addColumn<bool>("unlimited");
        QTest::newRow("limited") << false;
        QTest::newRow("unlimited") << true;
    }
    void copiesTheSameFromScreenAndScrollback()
    {
        QFETCH(bool, unlimited);
        TerminalFixture t(40, 5);
        if (unlimited) {
            t.emulation.setHistory(HistoryTypeFile());
        }
        t.feed("abc\r\n\r\n  indented\r\nlast");
        for (bool scrolled : {false, true}) {
            if (scrolled) {
                t.feed("\r\n\r\n\r\n\r\n\r\n");
                QCOMPARE(scrollback(t), 4);
            }
            QCOMPARE(select(t, {20, 0}, {5, 2}), QStringLiteral("\n\n  inde"));
            QCOMPARE(select(t, {3, 0}, {30, 0}), QStringLiteral("\n"));
            QCOMPARE(select(t, {2, 0}, {30, 0}), QStringLiteral("c\n"));
            QCOMPARE(select(t, {5, 0}, {10, 3}, true), QStringLiteral("\n\nented\n\n"));
            QCOMPARE(select(t, {0, 3}, {3, 3}), QStringLiteral("last"));
        }
    }
};

QTEST_MAIN(TestScreen)
#include "tst_screen.moc"

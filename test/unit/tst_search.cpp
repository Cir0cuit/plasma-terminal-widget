// SPDX-License-Identifier: GPL-2.0-or-later
//
// Searching the scrollback: which cells a match has, in which order matches
// come, and that a long search goes on in portions while output arrives.

#include "terminalfixture.h"

#include "HistorySearch.h"
#include "Screen.h"

#include <QSignalSpy>
#include <QtTest>

using namespace Konsole;

using Match = QList<int>; // first column and line, last column and line

class TestSearch : public QObject
{
    Q_OBJECT

private:
    // Selects the match, as the view does.
    static Match find(TerminalFixture &t,
                      const QString &text,
                      HistorySearch::Direction direction = HistorySearch::FromWindow,
                      Qt::CaseSensitivity caseSensitivity = Qt::CaseInsensitive)
    {
        HistorySearch search;
        Match match;
        int answers = 0;
        connect(&search, &HistorySearch::matchFound, &search, [&](QPoint first, QPoint last) {
            ++answers;
            match = {first.x(), first.y(), last.x(), last.y()};
            t.window->screen()->setSelectionStart(first.x(), first.y(), false);
            t.window->screen()->setSelectionEnd(last.x(), last.y());
        });
        connect(&search, &HistorySearch::noMatchFound, &search, [&] {
            ++answers;
        });
        search.start(t.window, text, caseSensitivity, direction);
        if (!QTest::qWaitFor([&] {
                return answers > 0;
            })) {
            return {-1};
        }
        return answers == 1 && !search.isActive() ? match : Match{-2};
    }

    static QByteArray numbered(int from, int to)
    {
        QByteArray output;
        for (int i = from; i < to; ++i) {
            output += "line " + QByteArray::number(i) + ".\r\n";
        }
        return output;
    }

private Q_SLOTS:
    void directions()
    {
        TerminalFixture t(20, 5);
        t.feed("one\r\nx one one\r\n\r\n\r\none\r\n\r\n\r\n\r\nlast");
        // The window shows lines 4 to 8.
        QCOMPARE(t.window->currentLine(), 4);
        const Match first{0, 0, 2, 0};
        const Match second{2, 1, 4, 1};
        const Match third{6, 1, 8, 1};
        const Match fourth{0, 4, 2, 4};
        QCOMPARE(find(t, "one"), fourth);
        QCOMPARE(find(t, "one", HistorySearch::Up), third);
        // That one is not visible, so the search starts from the window again.
        QCOMPARE(find(t, "one", HistorySearch::Up), fourth);
        QCOMPARE(find(t, "one", HistorySearch::Down), first);

        t.window->scrollTo(0);
        QCOMPARE(find(t, "one", HistorySearch::Down), second);
        QCOMPARE(find(t, "one", HistorySearch::Down), third);
        QCOMPARE(find(t, "one", HistorySearch::Down), fourth);
        QCOMPARE(find(t, "one", HistorySearch::Down), first);
        QCOMPARE(find(t, "one", HistorySearch::Up), fourth);
        QCOMPARE(find(t, "one", HistorySearch::Up), third);
        QCOMPARE(find(t, "one", HistorySearch::Up), second);
        QCOMPARE(find(t, "one", HistorySearch::Up), first);
        // While typing it stays with the last one that can be seen.
        QCOMPARE(find(t, "one"), fourth);

        QCOMPARE(find(t, "last", HistorySearch::Up), Match({0, 8, 3, 8}));
        QCOMPARE(find(t, "last", HistorySearch::Up), Match({0, 8, 3, 8}));
        QCOMPARE(find(t, "last", HistorySearch::Down), Match({0, 8, 3, 8}));
        QCOMPARE(find(t, "missing", HistorySearch::Up), Match());
        QCOMPARE(find(t, "missing", HistorySearch::Down), Match());
    }

    void repeatedCharacters()
    {
        TerminalFixture t(20, 3);
        t.feed("aaaaa");
        QCOMPARE(find(t, "aa", HistorySearch::Up), Match({3, 0, 4, 0}));
        QCOMPARE(find(t, "aa", HistorySearch::Up), Match({1, 0, 2, 0}));
        QCOMPARE(find(t, "aa", HistorySearch::Up), Match({3, 0, 4, 0}));
        t.window->screen()->clearSelection();
        QCOMPARE(find(t, "aa", HistorySearch::Down), Match({0, 0, 1, 0}));
        QCOMPARE(find(t, "aa", HistorySearch::Down), Match({2, 0, 3, 0}));
        QCOMPARE(find(t, "aa", HistorySearch::Down), Match({0, 0, 1, 0}));
    }

    void literalAndCase()
    {
        TerminalFixture t(40, 3);
        t.feed("a.b [x]* \\d+ ^$ Needle \xc3\x89t\xc3\xa9");
        QCOMPARE(find(t, "a.b"), Match({0, 0, 2, 0}));
        QCOMPARE(find(t, "a?b"), Match());
        QCOMPARE(find(t, "."), Match({1, 0, 1, 0}));
        QCOMPARE(find(t, "[x]* \\d+ ^$"), Match({4, 0, 14, 0}));
        QCOMPARE(find(t, "nEEDLE"), Match({16, 0, 21, 0}));
        QCOMPARE(find(t, "needle", HistorySearch::Up, Qt::CaseSensitive), Match());
        QCOMPARE(find(t, "Needle", HistorySearch::Up, Qt::CaseSensitive), Match({16, 0, 21, 0}));
        QCOMPARE(find(t, QStringLiteral("\u00e9T\u00c9")), Match({23, 0, 25, 0}));
        t.feed("\r\nStra\xc3\x9f" "e \U00010400 end");
        QCOMPARE(find(t, QStringLiteral("STRA\u00dfE \U00010428 END")), Match({0, 1, 11, 1}));
    }

    void wrappedLines_data()
    {
        QTest::addColumn<bool>("file");
        QTest::addColumn<bool>("scrolled");
        QTest::newRow("on the screen") << false << false;
        QTest::newRow("in the scrollback") << false << true;
        QTest::newRow("in the unlimited scrollback") << true << true;
    }
    void wrappedLines()
    {
        QFETCH(bool, file);
        QFETCH(bool, scrolled);
        TerminalFixture t(10, 8);
        if (file) {
            t.emulation.setHistory(HistoryTypeFile());
        }
        // The double-width character does not fit into the last column.
        t.feed("01234567needle and more needles\r\nneed\r\nle\r\n123456789\u4e2dx");
        if (scrolled) {
            t.feed(QByteArray(20, '\n'));
        }
        for (const auto direction : {HistorySearch::Up, HistorySearch::Down}) {
            t.window->screen()->clearSelection();
            QCOMPARE(find(t, "needles", direction), Match({4, 2, 0, 3}));
            t.window->screen()->clearSelection();
            QCOMPARE(find(t, "9\u4e2dx", direction), Match({8, 6, 2, 7}));
            // from the first line to the last
            QCOMPARE(find(t, "7needle and more needles", direction), Match({7, 0, 0, 3}));
            QCOMPARE(find(t, "7needle and more needless", direction), Match());
        }
        t.window->scrollTo(0);
        t.window->screen()->clearSelection();
        QCOMPARE(find(t, "needle", HistorySearch::Down), Match({8, 0, 3, 1}));
        QCOMPARE(find(t, "needle", HistorySearch::Down), Match({4, 2, 9, 2}));
        QCOMPARE(find(t, "needle", HistorySearch::Down), Match({8, 0, 3, 1}));
        QCOMPARE(find(t, "needle", HistorySearch::Up), Match({4, 2, 9, 2}));
        QCOMPARE(find(t, "needle", HistorySearch::Up), Match({8, 0, 3, 1}));
    }

    // One found by starting again reaches over the place where the search began.
    void matchAcrossTheOrigin()
    {
        TerminalFixture t(10, 3);
        t.feed("a\r\nb\r\n01234567needle\r\nc\r\nd\r\ne");
        t.window->scrollTo(0); // ends in the middle of it
        QCOMPARE(find(t, "needle"), Match({8, 2, 3, 3}));
        t.window->screen()->clearSelection();
        t.window->scrollTo(3); // starts in the middle of it
        QCOMPARE(find(t, "needle", HistorySearch::Down), Match({8, 2, 3, 3}));
    }

    void wideCharacters_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("last");
        QTest::newRow("wide") << QStringLiteral("\u6587") << 2 << 2;
        QTest::newRow("behind wide ones") << QStringLiteral("ab") << 4 << 5;
        QTest::newRow("emoji") << QStringLiteral("\U0001F600") << 6 << 6;
        QTest::newRow("across an emoji") << QStringLiteral("b\U0001F600c") << 5 << 8;
        QTest::newRow("icon") << QStringLiteral("\U000F0001") << 9 << 9;
        QTest::newRow("accent") << QStringLiteral("e\u0301") << 10 << 10;
        QTest::newRow("skin tone") << QStringLiteral("\U0001F44D\U0001F3FDz") << 11 << 13;
        QTest::newRow("only the thumb") << QStringLiteral("\U0001F44D") << 11 << 11;
    }
    void wideCharacters()
    {
        QFETCH(QString, text);
        QFETCH(int, first);
        QFETCH(int, last);
        TerminalFixture t(20, 3);
        const QString line = QStringLiteral("\u4e2d\u6587ab\U0001F600c\U000F0001e\u0301\U0001F44D\U0001F3FDz");
        t.feed("\r\n" + line.toUtf8());
        QCOMPARE(find(t, text), Match({first, 1, last, 1}));
        QVERIFY(t.window->selectedText(true).startsWith(text.first(1)));
        t.window->screen()->clearSelection();
        t.feed("\r\n\r\n\r\n\r\n");
        QCOMPARE(find(t, text, HistorySearch::Down), Match({first, 1, last, 1}));
        QCOMPARE(find(t, text, HistorySearch::Up), Match({first, 1, last, 1}));
    }

    // Longer than a portion, with both kinds of scrollback
    void longScrollback_data()
    {
        QTest::addColumn<bool>("file");
        QTest::newRow("limited") << false;
        QTest::newRow("unlimited") << true;
    }
    void longScrollback()
    {
        QFETCH(bool, file);
        TerminalFixture t(40, 10, 30000);
        if (file) {
            t.emulation.setHistory(HistoryTypeFile());
        }
        t.feed(numbered(0, 25000));
        for (const int line : {49, 12344, 24989, 0, 99, 100, 101, 24999}) {
            const QString text = QStringLiteral("line %1.").arg(line);
            const Match match{0, line, int(text.size()) - 1, line};
            t.window->screen()->clearSelection();
            QCOMPARE(find(t, text, HistorySearch::Up), match);
            QCOMPARE(find(t, text, HistorySearch::Up), match);
            t.window->screen()->clearSelection();
            QCOMPARE(find(t, text, HistorySearch::Down), match);
            t.window->scrollTo(line);
            QCOMPARE(find(t, text, HistorySearch::Down), match);
            QCOMPARE(find(t, text), match);
            t.window->scrollTo(25000);
        }
    }

    // A line that is far longer than the window and than a portion
    void oneEndlessLine()
    {
        TerminalFixture t(10, 5);
        t.emulation.setHistory(HistoryTypeFile());
        t.feed(QByteArray(200000, 'x') + "needle" + QByteArray(200000, 'x'));
        QCOMPARE(find(t, "xneedlex", HistorySearch::Up), Match({9, 19999, 6, 20000}));
        QCOMPARE(find(t, "xneedlex", HistorySearch::Down), Match({9, 19999, 6, 20000}));
        QCOMPARE(find(t, "needlez", HistorySearch::Down), Match());
    }

    // Lines of the unlimited scrollback keep their length in a narrower window.
    void linesWiderThanTheWindow()
    {
        TerminalFixture t(40, 5);
        t.emulation.setHistory(HistoryTypeFile());
        t.feed("visible                       hidden\r\n" + QByteArray(20, '\n'));
        t.resize(20, 5);
        QCOMPARE(find(t, "visible"), Match({0, 0, 6, 0}));
        QCOMPARE(find(t, "hidden"), Match());
    }

    // A long search does not hold up the event loop, and what arrives in
    // between, or drops the lines it has yet to read, does not mislead it.
    void outputDuringTheSearch_data()
    {
        QTest::addColumn<bool>("full");
        QTest::addColumn<HistorySearch::Direction>("direction");
        QTest::newRow("unlimited, up") << false << HistorySearch::Up;
        QTest::newRow("unlimited, down") << false << HistorySearch::Down;
        QTest::newRow("dropping lines, up") << true << HistorySearch::Up;
        QTest::newRow("dropping lines, down") << true << HistorySearch::Down;
    }
    void outputDuringTheSearch()
    {
        QFETCH(bool, full);
        QFETCH(HistorySearch::Direction, direction);
        constexpr int Lines = 20000;
        TerminalFixture t(20, 10, Lines);
        if (!full) {
            t.emulation.setHistory(HistoryTypeFile());
        }
        t.feed(numbered(0, Lines + 100));
        t.window->setTrackOutput(false);
        const int needle = Lines / 2;
        if (direction == HistorySearch::Down) {
            t.window->scrollTo(1000);
        }

        HistorySearch search(nullptr, 0); // the smallest portions
        QSignalSpy found(&search, &HistorySearch::matchFound);
        QSignalSpy missing(&search, &HistorySearch::noMatchFound);
        search.start(t.window, QStringLiteral("line %1.").arg(needle), Qt::CaseSensitive, direction);
        QVERIFY(search.isActive());
        int number = Lines + 100;
        while (search.isActive()) {
            t.feed(numbered(number, number + 50));
            number += 50;
            QCoreApplication::processEvents();
        }
        QCOMPARE(missing.size(), 0);
        QCOMPARE(found.size(), 1);
        const QPoint first = found.at(0).at(0).toPoint();
        std::vector<Character> cells;
        t.window->screen()->readLine(first.y(), cells);
        QString text;
        for (const Character &cell : cells) {
            appendCharacter(text, cell);
        }
        QCOMPARE(text.trimmed(), QStringLiteral("line %1.").arg(needle));
    }

    // Everything the search relies on goes away in the middle of it.
    void changesDuringTheSearch()
    {
        TerminalFixture t(20, 10);
        const auto fill = [&t] {
            t.emulation.setHistory(HistoryTypeFile());
            t.feed(numbered(0, 20000));
        };
        HistorySearch search(nullptr, 0); // the smallest portions
        QSignalSpy found(&search, &HistorySearch::matchFound);
        QSignalSpy missing(&search, &HistorySearch::noMatchFound);
        const auto start = [&] {
            search.start(t.window, QStringLiteral("nothing"), Qt::CaseInsensitive, HistorySearch::Up);
            QVERIFY(search.isActive());
            QCoreApplication::processEvents();
            QVERIFY(search.isActive());
        };
        fill();

        start();
        t.resize(30, 12);
        QTRY_COMPARE(missing.size(), 1);

        start();
        t.feed("\x1b[?1049h\x1b[Hnothing");
        QTRY_COMPARE(found.size(), 1);
        QCOMPARE(found.at(0).at(0).toPoint(), QPoint(0, 0));
        t.feed("\x1b[?1049l");

        start();
        t.emulation.clearHistory();
        QTRY_COMPARE(missing.size(), 2);

        fill();
        start();
        search.cancel();
        QVERIFY(!search.isActive());
        start();
        search.start(t.window, QStringLiteral("line 19999."), Qt::CaseInsensitive, HistorySearch::Up);
        QCOMPARE(found.size(), 2);
        QTest::qWait(50);
        QCOMPARE(found.size(), 2);
        QCOMPARE(missing.size(), 2);
    }
};

QTEST_MAIN(TestSearch)
#include "tst_search.moc"

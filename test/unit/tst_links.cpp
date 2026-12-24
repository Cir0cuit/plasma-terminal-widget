// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which address linkAt() finds at a cell of the terminal, if any.

#include "Links.h"
#include "Screen.h"
#include "terminalfixture.h"

#include <QElapsedTimer>
#include <QtTest>

using namespace Konsole;

class TestLinks : public QObject
{
    Q_OBJECT

private:
    static Link link(TerminalFixture &t, int column, int line)
    {
        const Screen *screen = t.window->screen();
        return linkAt(
            [screen](int number, std::vector<Character> &cells) {
                return screen->readLine(number, cells);
            },
            QPoint(column, line));
    }

    // As the display has it: every line in the window has all its columns.
    static Link linkInImage(TerminalFixture &t, int column, int line)
    {
        const auto image = t.window->getImage();
        const auto properties = t.window->getLineProperties();
        const int columns = t.window->windowColumns();
        const int top = t.window->currentLine();
        return linkAt(
            [&](int number, std::vector<Character> &cells) {
                const int row = number - top;
                if (row < 0 || row >= t.window->windowLines()) {
                    return t.window->screen()->readLine(number, cells);
                }
                cells.assign(image.begin() + row * columns, image.begin() + (row + 1) * columns);
                return bool(properties[row] & LINE_WRAPPED);
            },
            QPoint(column, line));
    }

private Q_SLOTS:
    // Every cell of the line gives the address or nothing. The expected
    // addresses are separated by blanks.
    void findsAddresses_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("addresses");
        const auto row = [](const char *name, const char *line, const char *addresses) {
            QTest::newRow(name) << QString::fromUtf8(line) << QString::fromUtf8(addresses);
        };
        row("https", "see https://kde.org/x for", "https://kde.org/x");
        row("whole line", "https://kde.org", "https://kde.org");
        row("http and port", "http://localhost:3000/", "http://localhost:3000/");
        row("upper case", "HTTPS://KDE.org/A", "HTTPS://KDE.org/A");
        row("mailto", "mailto:a.b@kde.org?subject=x", "mailto:a.b@kde.org?subject=x");
        row("address in 6", "http://[::1]:8080/x", "http://[::1]:8080/x");
        row("query", "https://a.org/?q=a+b&c=%20d;e#f-g_h~i", "https://a.org/?q=a+b&c=%20d;e#f-g_h~i");
        row("comma inside", "https://a.org/1,2.3!4:5'6*7$8", "https://a.org/1,2.3!4:5'6*7$8");
        row("two", "https://a.org http://b.org/", "https://a.org http://b.org/");

        row("full stop", "See https://a.org/x.", "https://a.org/x");
        row("ellipsis", "https://a.org/x...", "https://a.org/x");
        row("comma", "https://a.org/, https://b.org;", "https://a.org/ https://b.org");
        row("colon", "https://a.org: https://b.org!", "https://a.org https://b.org");
        row("question", "https://a.org/x?", "https://a.org/x");
        row("parentheses", "(https://a.org/x)", "https://a.org/x");
        row("parentheses and stop", "(see https://a.org/x).", "https://a.org/x");
        row("parentheses inside", "https://a.org/K_(b) (https://a.org/K_(b))", "https://a.org/K_(b) https://a.org/K_(b)");
        row("brackets", "[https://a.org/x]", "https://a.org/x");
        row("brackets inside", "https://a.org/?f[a]=1", "https://a.org/?f[a]=1");
        row("crossed brackets", "([https://a.org/x)]", "https://a.org/x");
        row("bracket left open", "https://a.org/x(see", "https://a.org/x");
        row("markdown", "[text](https://a.org/x), [https://b.org](https://c.org)", "https://a.org/x https://b.org https://c.org");
        row("markdown bold", "**https://a.org/x** __https://b.org/__", "https://a.org/x https://b.org/");
        row("angle brackets", "<https://a.org/x>", "https://a.org/x");
        row("double quotes", "href=\"https://a.org/x\"", "https://a.org/x");
        row("single quotes", "'https://a.org/x','https://b.org'", "https://a.org/x https://b.org");
        row("single quotes in code", "get('https://a.org/x').then", "https://a.org/x");
        row("apostrophe", "'https://a.org/Earth's_x'", "https://a.org/Earth's_x");
        row("backtick", "`https://a.org/x`", "https://a.org/x");
        row("escape in JSON", "\"https://a.org/x\\n\"", "https://a.org/x");
        row("table", "|https://a.org/x|\u2502https://b.org\u2502", "https://a.org/x https://b.org");
        row("icon", "\uE0B0https://a.org\uE0B0", "https://a.org");
        row("CJK punctuation", "\u8bf7\u770bhttps://a.org/x\u3002\u8c22\u8c22", "https://a.org/x");
        row("other scripts", "https://pl.wikipedia.org/wiki/\u017b\u00f3\u0142w.", "https://pl.wikipedia.org/wiki/\u017b\u00f3\u0142w");
        row("after wide characters", "\u4e2d\u6587 \U0001F600 https://a.org/x", "https://a.org/x");
        row("wide characters inside", "https://a.org/\u4e2d\u6587/x y", "https://a.org/\u4e2d\u6587/x");
        row("wide character at the end", "https://a.org/\u4e2d", "https://a.org/\u4e2d");
        row("combining accent", "https://a.org/cafe\u0301", "https://a.org/cafe\u0301");
        row("above U+FFFF", "https://a.org/\U00020000x", "https://a.org/\U00020000x");

        row("file", "file:///etc/passwd", "");
        row("other schemes", "ftp://a.org javascript:alert(1) ssh://a.org data:text/html,x", "");
        row("scheme with http in it", "git+https://a.org xhttp://a.org view-source:x", "");
        row("no scheme", "www.kde.org a@kde.org", "");
        row("no host", "https:// http://. https:/x https", "");
        row("no recipient", "mailto: mailto:x mailto:@b", "");
        row("bad port", "http://a.org:port/", "");
    }
    void findsAddresses()
    {
        QFETCH(QString, line);
        QFETCH(QString, addresses);
        TerminalFixture t(100, 3);
        t.feed(line.toUtf8());

        const QStringList expected = addresses.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QStringList found;
        Link last;
        for (int column = 0; column < 100; ++column) {
            const Link here = link(t, column, 0);
            if (here.isEmpty()) {
                QVERIFY2(last.isEmpty() || column > last.last.x(), "a gap in the link");
                continue;
            }
            QVERIFY(here.first.x() <= column && column <= here.last.x());
            if (here != last) {
                QCOMPARE(here.first, QPoint(column, 0));
                found << here.address;
            }
            last = here;
        }
        QCOMPARE(found, expected);
    }

    // The same from each cell, whatever the width; the cells hold the address.
    void wrappedLines_data()
    {
        QTest::addColumn<QString>("address");
        QTest::newRow("letters") << QStringLiteral("https://kde.org/a/long/path?with=a&query=(b)#end");
        QTest::newRow("wide") << QStringLiteral("https://kde.org/\u4e2d\u6587\u4e2d\u6587a\u4e2d\u6587\u4e2d\u6587\u4e2d\u6587/x");
        QTest::newRow("above U+FFFF") << QStringLiteral("https://kde.org/\U00020000a\U00020000\U00020000e\u0301/x");
    }
    void wrappedLines()
    {
        QFETCH(QString, address);
        for (int columns = 2; columns < 70; ++columns) {
            for (const QString &before : {QString(), QStringLiteral("ab "), QStringLiteral("\u4e2d(")}) {
                TerminalFixture t(columns, 4);
                t.feed((QStringLiteral("x\r\n") + before + address + QStringLiteral(").\r\nnext\r\nz")).toUtf8());
                const Screen *screen = t.window->screen();
                const int lines = t.window->lineCount();
                Link whole;
                int cells = 0;
                for (int line = 0; line < lines; ++line) {
                    for (int column = 0; column < columns; ++column) {
                        const Link here = link(t, column, line);
                        QCOMPARE(linkInImage(t, column, line), here);
                        if (here.isEmpty()) {
                            continue;
                        }
                        ++cells;
                        QCOMPARE(here.address, address);
                        QVERIFY(whole.isEmpty() || here == whole);
                        whole = here;
                    }
                }
                QVERIFY2(!whole.isEmpty(), qPrintable(QString::number(columns)));

                QString text;
                int expectedCells = 0;
                std::vector<Character> row;
                for (int line = whole.first.y(); line <= whole.last.y(); ++line) {
                    screen->readLine(line, row);
                    for (int column = line == whole.first.y() ? whole.first.x() : 0; column < int(row.size()); ++column) {
                        if (line == whole.last.y() && column > whole.last.x()) {
                            break;
                        }
                        appendCharacter(text, row[column]);
                        ++expectedCells;
                    }
                }
                QCOMPARE(text, address);
                QCOMPARE(cells, expectedCells);
            }
        }
    }

    // It ends in the last column, and what is below is another line.
    void lastColumn()
    {
        const QByteArray address = "https://kde.org/abcd";
        TerminalFixture t(int(address.size()), 5);
        t.feed(address + "\r\nnext\r\n" + address + "\r\n" + address);
        for (int line : {0, 2, 3}) {
            QCOMPARE(link(t, 19, line).address, QString::fromLatin1(address));
            QCOMPARE(link(t, 19, line).last, QPoint(19, line));
        }
        QVERIFY(link(t, 0, 1).isEmpty());
        QVERIFY(link(t, 0, 4).isEmpty());
        for (const QPoint outside : {QPoint(-1, 0), QPoint(20, 0), QPoint(0, -1), QPoint(0, 5), QPoint(0, 1000)}) {
            QVERIFY(link(t, outside.x(), outside.y()).isEmpty());
        }
    }

    // What cannot be seen does not become a part of the address.
    void invisibleText()
    {
        TerminalFixture t(60, 3);
        t.feed("https://a.org\x1b[8m.evil.org\x1b[0m/x\r\nhttps://a.org\x1b[31;41m.evil.org");
        QCOMPARE(link(t, 3, 0).address, QStringLiteral("https://a.org"));
        QVERIFY(link(t, 15, 0).isEmpty());
        QCOMPARE(link(t, 3, 1).address, QStringLiteral("https://a.org"));
    }

    void hugeText()
    {
        TerminalFixture t(80, 5, 100000);
        t.feed("https://kde.org/" + QByteArray(4000000, 'a') + " https://kde.org/" + QByteArray(2000, 'b'));
        const int lines = t.window->lineCount();
        QElapsedTimer timer;
        timer.start();
        QVERIFY(link(t, 3, 0).isEmpty());
        QVERIFY(link(t, 3, lines / 2).isEmpty());
        QCOMPARE(link(t, 3, lines - 1).address.size(), 2016);
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
    }
};

QTEST_GUILESS_MAIN(TestLinks)
#include "tst_links.moc"

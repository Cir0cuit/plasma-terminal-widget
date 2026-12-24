// SPDX-License-Identifier: GPL-2.0-or-later
//
// Characters that are more than the 16 bits of a cell: those above U+FFFF and
// characters with combining marks. How many cells they take, how the screen
// and the scrollback keep them, and what is copied.

#include "terminalfixture.h"

#include "Filter.h"
#include "HistorySearch.h"
#include "Screen.h"
#include "TerminalCharacterDecoder.h"

#include <QTextStream>
#include <QtTest>

using namespace Konsole;

namespace
{
// The number-th of many different sequences
QString sequence(int number)
{
    return QChar(0x4e00 + number / 1000) + QString::number(number);
}

struct Cells : ExtendedCharTable::User {
    QVector<Character> cells;

    void add(ushort key)
    {
        cells << Character(key);
        cells.last().rendition = RE_EXTENDED_CHAR;
    }
    void markExtendedChars(ExtendedCharTable &table) const override
    {
        table.markUsed(cells);
    }
};
}

class TestCharacters : public QObject
{
    Q_OBJECT

private:
    static QString select(TerminalFixture &t, QPoint from, QPoint to, bool block = false)
    {
        Screen *screen = t.window->screen();
        screen->setSelectionStart(from.x(), from.y(), block);
        screen->setSelectionEnd(to.x(), to.y());
        return screen->selectedText(true);
    }

    // All text of the scrollback and the screen, wrapped lines joined
    static QString text(TerminalFixture &t)
    {
        QString result;
        QTextStream stream(&result);
        PlainTextDecoder decoder;
        decoder.begin(&stream);
        t.emulation.writeToStream(&decoder, 0, t.emulation.lineCount() - 1);
        decoder.end();
        while (result.endsWith(QLatin1Char('\n')) || result.endsWith(QLatin1Char(' '))) {
            result.chop(1);
        }
        return result;
    }

    // Makes the table remove everything that is not in use
    static void overflowTable()
    {
        static int number = 0;
        for (int i = 0; i < 3 * ExtendedCharTable::Capacity; ++i) {
            ExtendedCharTable::instance.createExtendedChar(sequence(number++));
        }
    }

private Q_SLOTS:
    void widths_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("columns");
        QTest::newRow("emoji") << QStringLiteral("\U0001F600") << 2;
        QTest::newRow("nf-md icon") << QStringLiteral("\U000F0001") << 1;
        QTest::newRow("nf-fa icon") << QStringLiteral("\uF015") << 1;
        QTest::newRow("rare Chinese") << QStringLiteral("\U00020000") << 2;
        QTest::newRow("mathematical") << QStringLiteral("\U0001D400") << 1;
        QTest::newRow("last private use") << QStringLiteral("\U0010FFFD") << 1;
        // may be newer than the C library, which has no width for it
        QTest::newRow("no emoji yet") << QStringLiteral("\U0001FAFF") << 2;
        QTest::newRow("no letter yet") << QStringLiteral("\u0378") << 1;
        QTest::newRow("letter and accent") << QStringLiteral("e\u0301") << 1;
        QTest::newRow("three accents") << QStringLiteral("Z\u0334\u0301\u035a") << 1;
        QTest::newRow("wide and accent") << QStringLiteral("\u4e2d\u0301") << 2;
        QTest::newRow("Korean letters") << QStringLiteral("\u1112\u1161\u11ab") << 2;
        QTest::newRow("Thai") << QStringLiteral("\u0e17\u0e35\u0e48") << 1;
        // as fish, tmux and Konsole count them
        QTest::newRow("heart") << QStringLiteral("\u2764") << 1;
        QTest::newRow("colored heart") << QStringLiteral("\u2764\ufe0f") << 2;
        QTest::newRow("heart as text") << QStringLiteral("\u2764\ufe0e") << 1;
        QTest::newRow("key") << QStringLiteral("1\ufe0f\u20e3") << 2;
        QTest::newRow("wide and variation") << QStringLiteral("\u2705\ufe0f") << 2;
        QTest::newRow("skin tone") << QStringLiteral("\U0001F44D\U0001F3FD") << 2;
        QTest::newRow("skin tone after variation") << QStringLiteral("\u261d\ufe0f\U0001F3FD") << 2;
        QTest::newRow("skin tone alone") << QStringLiteral("\U0001F3FD") << 2;
        QTest::newRow("skin tone after a letter") << QStringLiteral("a\U0001F3FD") << 3;
        QTest::newRow("flag") << QStringLiteral("\U0001F1F5\U0001F1F1") << 2;
        // as bash and fish count them
        QTest::newRow("joined emoji") << QStringLiteral("\U0001F469\u200d\U0001F4BB") << 4;
    }
    void widths()
    {
        QFETCH(QString, text);
        QFETCH(int, columns);
        TerminalFixture t(20, 2);
        t.feed("[" + text.toUtf8() + "]");
        QCOMPARE(t.rows().first(), QLatin1Char('[') + text + QLatin1Char(']'));
        QCOMPARE(t.window->screen()->getCursorX(), columns + 2);
        QCOMPARE(select(t, {0, 0}, {columns + 1, 0}), QLatin1Char('[') + text + QLatin1Char(']'));
        QVERIFY(text.endsWith(select(t, {columns, 0}, {columns, 0})));

        // and the same when every byte is a read of its own
        TerminalFixture slow(20, 2);
        for (char c : "[" + text.toUtf8() + "]") {
            slow.feed(QByteArray(1, c));
        }
        QCOMPARE(slow.rows(), t.rows());
        QCOMPARE(slow.window->screen()->getCursorX(), columns + 2);
    }

    void combinesWithTheCellBeforeTheCursor()
    {
        const QString accent = QStringLiteral("\u0301");
        TerminalFixture t(5, 3);
        // there is nothing before the first cell
        t.feed("\u0301" "ab");
        QCOMPARE(t.rows().first(), QStringLiteral("ab"));
        t.feed("\x1b[2G\u0301");
        QCOMPARE(t.rows().first(), QLatin1Char('a') + accent + QLatin1Char('b'));
        // a cell nothing was written to
        t.feed("\x1b[5G\u0301");
        QCOMPARE(t.rows().first(), QLatin1Char('a') + accent + QStringLiteral("b ") + QLatin1Char(' ') + accent);
        // the last column does not wrap, and a wrapped line goes on
        t.feed("\x1b[2J\x1b[Habcde\u0301");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("abcde") + accent, QString(), QString()}));
        t.feed("f\r\u0302");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("abcde") + accent + QChar(0x302), QStringLiteral("f"), QString()}));
        t.feed("\x1b[3H\u0301");
        QCOMPARE(t.rows().at(1), QStringLiteral("f"));
        // colors stay those of the letter
        t.feed("\x1b[2J\x1b[H\x1b[44ma\x1b[0m\u0301");
        QVERIFY(t.window->getImage()[0].backgroundColor == CharacterColor(COLOR_SPACE_SYSTEM, 4));
        // there is an end to it
        t.feed("\x1b[2J\x1b[Ha" + accent.repeated(100000).toUtf8() + "b");
        QCOMPARE(t.rows().first(), QLatin1Char('a') + accent.repeated(ExtendedCharTable::MaxLength - 1) + QLatin1Char('b'));
    }

    void changesASelectedCharacter()
    {
        TerminalFixture t(10, 2);
        t.feed("abc");
        QCOMPARE(select(t, {0, 0}, {1, 0}), QStringLiteral("ab"));
        t.feed("\u0301");
        QVERIFY(t.window->screen()->hasSelection());
        t.feed("\x1b[2G\u0301");
        QVERIFY(!t.window->screen()->hasSelection());
    }

    // The variation selector turns a character of one cell into one of two.
    void widensTheLastCharacter()
    {
        const QString heart = QStringLiteral("\u2764\ufe0f");
        TerminalFixture t(5, 3);
        t.feed("abcd" + heart.toUtf8() + "e");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("abcd"), heart + QLatin1Char('e'), QString()}));
        QCOMPARE(select(t, {0, 0}, {2, 1}), QStringLiteral("abcd") + heart + QLatin1Char('e'));
        t.resize(20, 3);
        QCOMPARE(t.rows().first(), QStringLiteral("abcd") + heart + QLatin1Char('e'));
        // over what was there
        t.feed("\x1b[2J\x1b[Hab\u4e2d" "c\x1b[2G" + heart.toUtf8());
        QCOMPARE(t.rows().first(), QLatin1Char('a') + heart + QStringLiteral(" c"));
        t.feed("\x1b[2J\x1b[Habc\x1b[2G\x1b[4h" + heart.toUtf8() + "\x1b[4l");
        QCOMPARE(t.rows().first(), QLatin1Char('a') + heart + QStringLiteral("bc"));
        // no longer the last one
        t.feed("\x1b[2J\x1b[H\u2764\x1b[4G\ufe0f");
        QCOMPARE(t.window->screen()->getCursorX(), 4);
        t.resize(5, 3);
        t.feed("\x1b[2J\x1b[H\x1b[?7labcde" + heart.toUtf8() + "\x1b[?7h");
        QCOMPARE(t.rows().first(), QStringLiteral("abc") + heart);
        t.resize(1, 3);
        t.feed("\x1b[2J\x1b[H" + heart.toUtf8());
        QCOMPARE(t.rows().first(), heart);
    }

    void controlCharactersStayHidden()
    {
        TerminalFixture t(20, 2);
        t.feed("a\u0085\u2028\u2029\uFFFE\uFFFF\U0001FFFF\U0010FFFF" "b");
        QCOMPARE(t.rows().first(), QStringLiteral("ab"));
    }

    void decodesAcrossReads()
    {
        const QByteArray text = "a\U0001F600\U000F0001\u4e2d\u00e9z";
        TerminalFixture t(20, 2);
        for (char c : text) {
            t.feed(QByteArray(1, c));
        }
        QCOMPARE(t.rows().first(), QString::fromUtf8(text));

        // the read that starts the character also resets the terminal
        t.feed("\x1b" "c\xf0\x9f");
        t.feed("\x98\x80");
        QCOMPARE(t.rows().first(), QStringLiteral("\U0001F600"));

        // not a character at all
        t.feed("\x1b[2J\x1b[H\xf0\x9f");
        t.feed("ab");
        QCOMPARE(t.rows().first().remove(QChar(QChar::ReplacementCharacter)), QStringLiteral("ab"));
        t.feed("\xe4\xb8");
        t.feed("\x1b[2J\x1b[Hc\xe4");
        t.feed("\xb8\xad");
        QCOMPARE(t.rows().first(), QStringLiteral("c\u4e2d"));
    }

    void vt52Mode()
    {
        TerminalFixture t(20, 2);
        t.feed("ab\x1b[?2l\x1b" "D\U0001F600\u4e2dz");
        QCOMPARE(t.rows().first(), QStringLiteral("a\U0001F600\u4e2dz"));
    }

    void overwritesHalves()
    {
        TerminalFixture t(8, 2);
        t.feed("\U0001F600\U0001F680" "b\x1b[2Gx");
        QCOMPARE(t.rows().first(), QStringLiteral(" x\U0001F680" "b"));
        t.feed("\x1b[4G\U0001F600");
        QCOMPARE(t.rows().first(), QStringLiteral(" x \U0001F600"));
        t.feed("\x1b[5G\x1b[X");
        QCOMPARE(t.rows().first(), QStringLiteral(" x"));
        // no flags are left in the blanks
        const auto image = t.window->getImage();
        for (int column = 0; column < 8; ++column) {
            QVERIFY(!(image[column].rendition & RE_EXTENDED_CHAR));
        }
    }

    void wrapsAtTheLastColumn()
    {
        const QString smile = QStringLiteral("\U0001F600");
        TerminalFixture t(5, 3);
        t.feed("abcd" + smile.toUtf8() + "e");
        QCOMPARE(t.rows().first(), QStringLiteral("abcd"));
        QCOMPARE(t.rows().at(1), smile + QLatin1Char('e'));
        QCOMPARE(select(t, {0, 0}, {4, 1}), QStringLiteral("abcd") + smile + QStringLiteral("e\n"));
        t.feed("\x1b[?7l\x1b[2J\x1b[Habcd" + smile.toUtf8());
        QCOMPARE(t.rows().first(), QStringLiteral("abc") + smile);
        // REP
        t.feed("\x1b[?7h\x1b[2J\x1b[H" + smile.toUtf8() + "\x1b[1b");
        QCOMPARE(t.rows().first(), smile + smile);
    }

    void scrollback_data()
    {
        QTest::addColumn<int>("kind");
        QTest::newRow("limited") << 0;
        QTest::newRow("unlimited") << 1;
        QTest::newRow("compact") << 2;
    }
    void scrollback()
    {
        QFETCH(int, kind);
        TerminalFixture t(40, 5);
        const auto setKind = [&t](int kind) {
            switch (kind) {
            case 0:
                return t.emulation.setHistory(HistoryTypeBuffer(500));
            case 1:
                return t.emulation.setHistory(HistoryTypeFile());
            default:
                return t.emulation.setHistory(CompactHistoryType(500));
            }
        };
        setKind(kind);
        QString expected;
        for (int i = 0; i < 100; ++i) {
            const char32_t emoji = 0x1F300 + i;
            const QString line = QString::number(i) + QString::fromUcs4(&emoji, 1) + QStringLiteral("x");
            t.feed(line.toUtf8() + "\r\n");
            expected += line + QLatin1Char('\n');
        }
        expected.chop(1);
        QCOMPARE(text(t), expected);
        overflowTable();
        QCOMPARE(text(t), expected);
        QCOMPARE(select(t, {0, 0}, {39, 0}).trimmed(), QStringLiteral("0\U0001F300x"));
        if (kind != 2) {
            // the lines move to the other kind
            setKind(1 - kind);
            overflowTable();
            QCOMPARE(text(t), expected);
        }
        t.emulation.clearHistory();
        overflowTable();
        QVERIFY(expected.endsWith(text(t)));
        QVERIFY(!text(t).isEmpty());
    }

    void rewraps()
    {
        const QString line = QStringLiteral("a\U0001F600\U0001F680\U000F0001") + QString(3, QChar(0x4e2d)) + QStringLiteral("\U0001F600z");
        TerminalFixture t(20, 6);
        t.feed((line + QStringLiteral("\r\n1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n") + line + QStringLiteral("\r\n$")).toUtf8());
        const QString before = text(t);
        QVERIFY(before.startsWith(line));
        for (int columns : {12, 11, 5, 4, 3, 2, 1, 7, 20, 40}) {
            t.resize(columns, 6);
            QCOMPARE(text(t), before);
        }
    }

    // What is on the hidden screen and in the window counts as well
    void hiddenScreenIsInUse()
    {
        TerminalFixture t(20, 3);
        t.feed("\U0001F6001\x1b[?1049h\U0001F6802");
        overflowTable();
        QCOMPARE(t.rows().first(), QStringLiteral("\U0001F6802"));
        t.feed("\x1b[?1049l");
        QCOMPARE(t.rows().first(), QStringLiteral("\U0001F6001"));
    }

    // Search and links find text and need its cells.
    void findsTheCellsOfText_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<int>("column");
        QTest::newRow("letters") << QStringLiteral("abc") << 3;
        QTest::newRow("wide") << QStringLiteral("\u4e2d\u6587") << 4;
        QTest::newRow("emoji") << QStringLiteral("\U0001F600\U0001F600") << 4;
        QTest::newRow("icon") << QStringLiteral("\U000F0001 ") << 2;
        QTest::newRow("accents") << QStringLiteral("e\u0301e\u0301") << 2;
        QTest::newRow("variation and skin tone") << QStringLiteral("\u2764\ufe0f\U0001F44D\U0001F3FD") << 4;
    }
    void findsTheCellsOfText()
    {
        QFETCH(QString, before);
        QFETCH(int, column);
        const QString word = QStringLiteral("x\u4e2d\U0001F600z"); // 6 cells
        TerminalFixture t(20, 5);
        t.feed(("first\r\n" + before + word + "\r\n" + before + word + " \r\nlast").toUtf8());

        QList<int> found;
        const auto search = [&](int startColumn, int startLine) {
            found.clear();
            auto *search = new HistorySearch(&t.emulation, QRegExp(word), true, startColumn, startLine, nullptr);
            connect(search, &HistorySearch::matchFound, this, [&found](int startColumn, int startLine, int endColumn, int endLine) {
                found = {startColumn, startLine, endColumn, endLine};
            });
            search->search();
        };
        search(0, 0);
        QCOMPARE(found, QList<int>({column, 1, column + 5, 1}));
        QCOMPARE(select(t, {found[0], found[1]}, {found[2], found[3]}), word);
        search(column, 1);
        QCOMPARE(found, QList<int>({column, 1, column + 5, 1}));
        search(column + 1, 1);
        QCOMPARE(found, QList<int>({column, 2, column + 5, 2}));

        struct TextFilter : Filter {
            void process() override
            {
            }
            QPoint cell(int position)
            {
                int line = -1;
                int column = -1;
                getLineColumn(position, line, column);
                return {column, line};
            }
            using Filter::buffer;
        };
        TerminalImageFilterChain chain;
        auto owned = std::make_unique<TextFilter>();
        TextFilter *filter = owned.get();
        chain.addFilter(std::move(owned));
        chain.setImage(t.window->getImage(), 5, 20, t.window->getLineProperties());
        const int position = filter->buffer()->indexOf(word);
        QCOMPARE(filter->cell(position), QPoint(column, 1));
        QCOMPARE(filter->cell(position + word.size() - 1), QPoint(column + 5, 1));
        QCOMPARE(filter->cell(position + word.size()), QPoint(column + 6, 1));
    }

    // Many different characters: later ones are replaced when no key is left
    void moreCharactersThanKeys()
    {
        TerminalFixture t(80, 5);
        t.emulation.setHistory(HistoryTypeFile());
        QByteArray output;
        for (char32_t c = 0x20000; c < 0x2A000; ++c) {
            output += QString::fromUcs4(&c, 1).toUtf8();
        }
        for (char32_t c = 0xF0000; c < 0xF8000; ++c) {
            output += QString::fromUcs4(&c, 1).toUtf8();
        }
        t.feed(output);
        const QString result = text(t);
        QVERIFY(result.startsWith(QStringLiteral("\U00020000\U00020001")));
        QVERIFY(result.endsWith(QChar(QChar::ReplacementCharacter)));
        t.emulation.clearHistory();
        t.feed("\x1b[2J\x1b[3J\x1b[H");
        overflowTable();
        t.feed("\U000F7FFF");
        QCOMPARE(t.rows().first(), QStringLiteral("\U000F7FFF"));
    }

    void tableKeepsWhatIsInUse()
    {
        ExtendedCharTable &table = ExtendedCharTable::instance;
        Cells user;
        for (int i = 0; i < 1000; ++i) {
            user.add(table.createExtendedChar(sequence(i)));
        }
        QCOMPARE(table.createExtendedChar(sequence(7)), user.cells.at(7).charSequence);

        // many more than there are keys
        for (int i = 1000; i < 300000; ++i) {
            const ushort key = table.createExtendedChar(sequence(i));
            // what looks for blanks and second halves needs no table
            QVERIFY(key != 0 && !QChar(key).isSpace());
            QCOMPARE(table.lookupExtendedChar(key), sequence(i));
        }
        QVERIFY(table.size() <= ExtendedCharTable::Capacity);
        for (int i = 0; i < 1000; ++i) {
            QCOMPARE(table.lookupExtendedChar(user.cells.at(i).charSequence), sequence(i));
        }
    }

    void fullTableRefuses()
    {
        ExtendedCharTable &table = ExtendedCharTable::instance;
        {
            Cells user;
            for (int i = 0; i < ExtendedCharTable::Capacity; ++i) {
                const ushort key = table.createExtendedChar(sequence(i));
                if (key != 0) {
                    user.add(key);
                }
            }
            // left over from before: some did not fit at first
            for (int i = 0; user.cells.size() < ExtendedCharTable::Capacity && i < 1000000; ++i) {
                const ushort key = table.createExtendedChar(QLatin1Char('x') + sequence(i));
                if (key != 0) {
                    user.add(key);
                }
            }
            QCOMPARE(user.cells.size(), int(ExtendedCharTable::Capacity));
            // and it takes no time to say so
            QElapsedTimer clock;
            clock.start();
            for (int i = 0; i < 1000000; ++i) {
                QCOMPARE(table.createExtendedChar(QLatin1Char('y') + sequence(i)), ushort(0));
            }
            QVERIFY2(clock.elapsed() < 5000, qPrintable(QString::number(clock.elapsed())));
            QCOMPARE(table.lookupExtendedChar(user.cells.at(5).charSequence), sequence(5));
        }
        // nothing is in use any more
        int accepted = 0;
        for (int i = 0; i < 2 * ExtendedCharTable::Capacity; ++i) {
            accepted += table.createExtendedChar(QLatin1Char('z') + sequence(i)) != 0;
        }
        QVERIFY(accepted > ExtendedCharTable::Capacity);
    }

    void unknownKeyIsNoText()
    {
        QVERIFY(ExtendedCharTable::instance.lookupExtendedChar(0).isEmpty());
        QVERIFY(ExtendedCharTable::instance.lookupExtendedChar(' ').isEmpty());
    }
};

QTEST_MAIN(TestCharacters)
#include "tst_characters.moc"

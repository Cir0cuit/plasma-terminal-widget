// SPDX-License-Identifier: GPL-2.0-or-later
//
// Characters that are more than the 16 bits of a cell: those above U+FFFF and
// characters with combining marks. How many cells they take, how the screen
// and the scrollback keep them, and what is copied.

#include "terminalfixture.h"

#include "Screen.h"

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

private Q_SLOTS:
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

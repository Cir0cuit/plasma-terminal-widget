// SPDX-License-Identifier: GPL-2.0-or-later

#include "terminalfixture.h"

#include <QtTest>

class TestBasics : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void printsText()
    {
        TerminalFixture t(20, 4);
        t.feed("one\r\ntwo \x1b[1mbold\x1b[0m");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("one"), QStringLiteral("two bold"), QString(), QString()}));
    }

    void keepsScrollback()
    {
        TerminalFixture t(20, 2);
        t.feed("1\r\n2\r\n3\r\n4");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("3"), QStringLiteral("4")}));
        QCOMPARE(t.window->lineCount(), 4);
    }
};

QTEST_MAIN(TestBasics)
#include "tst_basics.moc"

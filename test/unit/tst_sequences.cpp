// SPDX-License-Identifier: GPL-2.0-or-later
//
// Reading control sequences: known ones work in every form, unknown ones leave
// nothing on the screen, and an open one never holds back later output.

#include "terminalfixture.h"

#include <QColor>
#include <QtTest>

using namespace Konsole;

class TestSequences : public QObject
{
    Q_OBJECT

private:
    static Character cell(TerminalFixture &t, int column, int row = 0)
    {
        return t.window->getImage()[row * t.window->windowColumns() + column];
    }

    // The styles of the first cell: bold, faint, italic, underline, blink
    static QString style(TerminalFixture &t)
    {
        const auto rendition = cell(t, 0).rendition;
        QString result;
        const std::pair<int, char> styles[] = {{RE_BOLD, 'b'}, {RE_FAINT, 'f'}, {RE_ITALIC, 'i'}, {RE_UNDERLINE, 'u'}, {RE_BLINK, 'k'}, {RE_REVERSE, 'r'}};
        for (const auto &[flag, name] : styles) {
            if (rendition & flag) {
                result += QLatin1Char(name);
            }
        }
        return result;
    }

private Q_SLOTS:
    void unknownSequencesShowNothing_data()
    {
        QTest::addColumn<QByteArray>("sequence");
        QTest::newRow("DCS XTGETTCAP") << QByteArray("\x1bP+q696e646e\x1b\\");
        QTest::newRow("DCS XTGETTCAP, BEL") << QByteArray("\x1bP+q696e646e\a");
        QTest::newRow("DCS DECRQSS") << QByteArray("\x1bP$q q\x1b\\");
        QTest::newRow("DCS sixel") << QByteArray("\x1bPq#0;2;0;0;0#0~~@@vv$\r\n#1~~\x1b\\");
        QTest::newRow("DCS long") << QByteArray("\x1bPq") + QByteArray(100000, '~') + QByteArray("\x1b\\");
        QTest::newRow("DCS empty") << QByteArray("\x1bP\x1b\\");
        QTest::newRow("DCS UTF-8") << QByteArray("\x1bP\xe4\xb8\xad\xf0\x9f\x98\x80\x1b\\");
        QTest::newRow("APC kitty graphics") << QByteArray("\x1b_Ga=T,f=100;iVBORw0KGgo=\x1b\\");
        QTest::newRow("PM") << QByteArray("\x1b^private\x1b\\");
        QTest::newRow("SOS") << QByteArray("\x1bXstart\x1b\\");
        QTest::newRow("OSC long") << QByteArray("\x1b]1337;File=:") + QByteArray(100000, 'A') + QByteArray("\a");
        QTest::newRow("OSC empty") << QByteArray("\x1b]\a");
        QTest::newRow("OSC without text") << QByteArray("\x1b]104\x1b\\");
        QTest::newRow("OSC huge number") << QByteArray("\x1b]99999999999999999999;x\a");
        QTest::newRow("OSC number only") << QByteArray("\x1b]") + QByteArray(252, '0') + QByteArray(";\a");
        QTest::newRow("OSC with a stray backslash") << QByteArray("\x1b]0;a\\b\x1b\\");
        QTest::newRow("DECRQM") << QByteArray("\x1b[?2026$p");
        QTest::newRow("DECRQM, ANSI mode") << QByteArray("\x1b[4$p");
        QTest::newRow("DECSCA") << QByteArray("\x1b[1\"q");
        QTest::newRow("DECSCL") << QByteArray("\x1b[62;1\"p");
        QTest::newRow("DECSTR") << QByteArray("\x1b[!p");
        QTest::newRow("DECCARA") << QByteArray("\x1b[1;1;2;2;1$r");
        QTest::newRow("DECRQCRA") << QByteArray("\x1b[1;1;1;1;1;1*y");
        QTest::newRow("XTPUSHSGR") << QByteArray("\x1b[#{");
        QTest::newRow("shift left") << QByteArray("\x1b[2 @");
        QTest::newRow("cursor shape, no number") << QByteArray("\x1b[ q");
        QTest::newRow("cursor shape") << QByteArray("\x1b[2 q");
        QTest::newRow("kitty keyboard, pop") << QByteArray("\x1b[<1u");
        QTest::newRow("kitty keyboard, pop default") << QByteArray("\x1b[<u");
        QTest::newRow("kitty keyboard, set") << QByteArray("\x1b[=1;1u");
        QTest::newRow("kitty keyboard, push") << QByteArray("\x1b[>1u");
        QTest::newRow("kitty keyboard, query") << QByteArray("\x1b[?u");
        QTest::newRow("tertiary attributes") << QByteArray("\x1b[=c");
        QTest::newRow("XTMODKEYS") << QByteArray("\x1b[>4;2m");
        QTest::newRow("XTVERSION") << QByteArray("\x1b[>0q");
        QTest::newRow("misplaced prefix") << QByteArray("\x1b[1?25h");
        QTest::newRow("two prefixes") << QByteArray("\x1b[?>1h");
        QTest::newRow("digit after an intermediate") << QByteArray("\x1b[1$2p");
        QTest::newRow("two intermediates") << QByteArray("\x1b[1$ q");
        QTest::newRow("unknown final character") << QByteArray("\x1b[1;2|");
        QTest::newRow("many arguments") << QByteArray("\x1b[") + QByteArray("1;").repeated(1000) + QByteArray("1v");
        QTest::newRow("long argument") << QByteArray("\x1b[") + QByteArray(1000, '9') + QByteArray("v");
        QTest::newRow("S7C1T") << QByteArray("\x1b F");
        QTest::newRow("96 character set") << QByteArray("\x1b-A");
        QTest::newRow("multibyte character set") << QByteArray("\x1b$(C");
        QTest::newRow("character set, two characters") << QByteArray("\x1b(%5");
        QTest::newRow("backslash alone") << QByteArray("\x1b\\");
        QTest::newRow("newline in a sequence") << QByteArray("\x1b[2\r q\x1b[2G");
    }
    void unknownSequencesShowNothing()
    {
        QFETCH(QByteArray, sequence);
        TerminalFixture t(20, 3);
        t.feed("[" + sequence + "]");
        QCOMPARE(t.rows(), QStringList({QStringLiteral("[]"), QString(), QString()}));
        QCOMPARE(style(t), QString());

        // the same in pieces
        TerminalFixture pieces(20, 3);
        pieces.feed("[");
        for (const char c : std::as_const(sequence)) {
            pieces.emulation.receiveData(&c, 1);
        }
        pieces.feed("]");
        QCOMPARE(pieces.rows(), t.rows());
    }

    // A character of another script is no command, whatever its low byte is.
    void otherScriptsAreNoCommands()
    {
        TerminalFixture t(20, 2);
        t.feed("ab\x1b\xc5\xa3" "c"); // U+0163, 'c' is a reset
        QCOMPARE(t.rows().first(), QStringLiteral("abc"));
        t.feed("\x1b[1\xe4\xb9\xad" "d"); // U+4E6D, 'm' is a style
        QCOMPARE(t.rows().first(), QStringLiteral("abcd"));
        QVERIFY(!(cell(t, 3).rendition & RE_BOLD));
    }

    void openStringsEnd_data()
    {
        QTest::addColumn<QByteArray>("start");
        QTest::newRow("OSC") << QByteArray("\x1b]0;abc");
        QTest::newRow("DCS") << QByteArray("\x1bPabc");
        QTest::newRow("APC") << QByteArray("\x1b_abc");
        QTest::newRow("PM") << QByteArray("\x1b^abc");
        QTest::newRow("SOS") << QByteArray("\x1bXabc");
    }
    void openStringsEnd()
    {
        QFETCH(QByteArray, start);
        for (const char *end : {"\x18", "\x1a", "\x1b" "c", "\x1b[m", "\x1b\\", "\a", "\x1b\x1b[m", "\x1b\x18"}) {
            TerminalFixture t(20, 2);
            t.feed("xy\r" + start);
            t.feed(end);
            t.feed("\x1b[Gtext");
            QCOMPARE(t.rows().first(), QStringLiteral("text"));
        }
        // the sequence that ends the string is carried out
        TerminalFixture t(20, 2);
        t.feed(start + "\x1b[1mtext");
        QCOMPARE(t.rows().first(), QStringLiteral("text"));
        QCOMPARE(style(t), QStringLiteral("b"));
    }

    void titles_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("BEL") << QByteArray("\x1b]0;one\a") << QStringList(QStringLiteral("0:one"));
        QTest::newRow("ST") << QByteArray("\x1b]2;one\x1b\\") << QStringList(QStringLiteral("2:one"));
        QTest::newRow("empty") << QByteArray("\x1b]2;\x1b\\") << QStringList(QStringLiteral("2:"));
        QTest::newRow("semicolon, backslash and UTF-8") << QByteArray("\x1b]0;a;\\b \xe4\xb8\xad\a") << QStringList(QStringLiteral("0:a;\\b \u4e2d"));
        QTest::newRow("control characters") << QByteArray("\x1b]0;a\r\n\tb\a") << QStringList(QStringLiteral("0:ab"));
        QTest::newRow("cancelled") << QByteArray("\x1b]0;one\x18") << QStringList();
        QTest::newRow("cut off by the next") << QByteArray("\x1b]0;one\x1b]0;two\a") << QStringList(QStringLiteral("0:two"));
        QTest::newRow("no number") << QByteArray("\x1b]one;two\a") << QStringList();
        QTest::newRow("other strings") << QByteArray("\x1bP0;one\x1b\\\x1b_0;one\x1b\\") << QStringList();
    }
    void titles()
    {
        QFETCH(QByteArray, output);
        QFETCH(QStringList, expected);
        TerminalFixture t(20, 2);
        QStringList titles;
        connect(&t.emulation, &Emulation::titleChanged, this, [&titles](int what, const QString &title) {
            titles << QString::number(what) + QLatin1Char(':') + title;
        });
        t.feed(output);
        QTest::qWait(60);
        QCOMPARE(titles, expected);
    }

    void styles_data()
    {
        QTest::addColumn<QByteArray>("parameters");
        QTest::addColumn<QString>("expected");
        QTest::newRow("plain underline") << QByteArray("4") << QStringLiteral("u");
        QTest::newRow("underline and italic") << QByteArray("4;3") << QStringLiteral("iu");
        QTest::newRow("curly underline") << QByteArray("4:3") << QStringLiteral("u");
        QTest::newRow("double underline") << QByteArray("4:2") << QStringLiteral("u");
        QTest::newRow("no underline") << QByteArray("4;4:0") << QString();
        QTest::newRow("curly between others") << QByteArray("1;4:3;7") << QStringLiteral("bur");
        QTest::newRow("underline colour") << QByteArray("58;5;1") << QString();
        QTest::newRow("underline colour, colons") << QByteArray("58:5:1") << QString();
        QTest::newRow("underline colour, RGB") << QByteArray("4;58;2;1;2;3;1") << QStringLiteral("bu");
        QTest::newRow("underline colour, RGB with colons") << QByteArray("4:3;58:2::1:2:3;1") << QStringLiteral("bu");
        QTest::newRow("underline colour, cut off") << QByteArray("58;2;1") << QString();
        QTest::newRow("underline colour, colons, cut off") << QByteArray("58:2:1;4") << QStringLiteral("u");
        QTest::newRow("underline colour, default") << QByteArray("4;59") << QStringLiteral("u");
        QTest::newRow("unknown with a value") << QByteArray("99:1") << QString();
        QTest::newRow("reset") << QByteArray("1;4;0") << QString();
        QTest::newRow("reset without a number") << QByteArray("1;4;") << QString();
        QTest::newRow("editor") << QByteArray("0;4:3;38;2;10;20;30;48;2;40;50;60;58:2::1:2:3;1;3") << QStringLiteral("biu");
        QTest::newRow("too many") << QByteArray("1") + QByteArray(";99").repeated(200) + QByteArray(";3") << QStringLiteral("b");
    }
    void styles()
    {
        QFETCH(QByteArray, parameters);
        QFETCH(QString, expected);
        TerminalFixture t(20, 2);
        t.feed("\x1b[" + parameters + "mx");
        QCOMPARE(style(t), expected);
    }

    void colours_data()
    {
        QTest::addColumn<QByteArray>("parameters");
        QTest::addColumn<int>("space");
        QTest::addColumn<int>("value");
        const int rgb = (255 << 16) | (10 << 8) | 20;
        QTest::newRow("system") << QByteArray("%1") << COLOR_SPACE_SYSTEM << 1;
        QTest::newRow("256") << QByteArray("%8;5;200") << COLOR_SPACE_256 << 200;
        QTest::newRow("256, colons") << QByteArray("%8:5:200") << COLOR_SPACE_256 << 200;
        QTest::newRow("RGB") << QByteArray("%8;2;255;10;20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB, colons") << QByteArray("%8:2:255:10:20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB, colons and colour space") << QByteArray("%8:2::255:10:20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB, colons, colour space and tolerance") << QByteArray("%8:2:1:255:10:20::") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB, first colon only") << QByteArray("%8:2;255;10;20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB, too large") << QByteArray("%8;2;9999;10;20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB after an underline colour") << QByteArray("58:2::1:2:3;%8;2;255;10;20") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB before an underline colour") << QByteArray("%8;2;255;10;20;58;2;1;2;3") << COLOR_SPACE_RGB << rgb;
        QTest::newRow("RGB between styles") << QByteArray("4;%8;2;255;10;20;3") << COLOR_SPACE_RGB << rgb;
    }
    void colours()
    {
        QFETCH(QByteArray, parameters);
        QFETCH(int, space);
        QFETCH(int, value);
        const CharacterColor expected(space, value);
        TerminalFixture t(20, 2);
        t.feed("\x1b[" + QByteArray(parameters).replace('%', '3') + "mx");
        QVERIFY(cell(t, 0).foregroundColor == expected);
        QVERIFY(cell(t, 0).backgroundColor == cell(t, 5).backgroundColor);
        t.feed("\x1b[0m\r\x1b[" + QByteArray(parameters).replace('%', '4') + "mx");
        QVERIFY(cell(t, 0).backgroundColor == expected);
        QVERIFY(cell(t, 0).foregroundColor == cell(t, 5).foregroundColor);
    }

    void colourQueries_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QByteArray>("expected");
        const QByteArray text = "rgb:1010/2020/3030";
        const QByteArray background = "rgb:ffff/fefe/0000";
        const QByteArray cursor = "rgb:0101/0202/0303";
        const QByteArray da = "\x1b[?1;2c";
        QTest::newRow("text, BEL") << QByteArray("\x1b]10;?\a") << "\x1b]10;" + text + "\a";
        QTest::newRow("background, ST") << QByteArray("\x1b]11;?\x1b\\") << "\x1b]11;" + background + "\x1b\\";
        QTest::newRow("cursor") << QByteArray("\x1b]12;?\a") << "\x1b]12;" + cursor + "\a";
        QTest::newRow("before the end marker") << QByteArray("\x1b]11;?\a\x1b[c") << "\x1b]11;" + background + "\a" + da;
        QTest::newRow("several") << QByteArray("\x1b]10;?;?\a") << "\x1b]10;" + text + "\a\x1b]11;" + background + "\a";
        QTest::newRow("second only") << QByteArray("\x1b]10;red;?\a") << "\x1b]11;" + background + "\a";
        QTest::newRow("too many") << QByteArray("\x1b]12;?;?;?\a") << "\x1b]12;" + cursor + "\a";
        QTest::newRow("change") << QByteArray("\x1b]11;#ff0000\a") << QByteArray();
        QTest::newRow("no colour") << QByteArray("\x1b]11;?\rrm -rf\a") << QByteArray();
        QTest::newRow("unfinished") << QByteArray("\x1b]11;?\x18") << QByteArray();
        QTest::newRow("palette") << QByteArray("\x1b]4;1;?\a") << QByteArray();
    }
    void colourQueries()
    {
        QFETCH(QByteArray, output);
        QFETCH(QByteArray, expected);
        TerminalFixture t(20, 2);
        QByteArray sent;
        int titles = 0;
        connect(&t.emulation, &Emulation::sendData, this, [&sent](const char *data, int length) {
            sent.append(data, length);
        });
        connect(&t.emulation, &Emulation::titleChanged, this, [&titles](int what) {
            titles += what >= 10 && what <= 12;
        });

        // nobody knows the colours
        t.feed("\x1b]11;?\a");
        QCOMPARE(sent, QByteArray());

        connect(&t.emulation, &Emulation::colorRequested, this, [](int what, QColor *color) {
            *color = what == 10 ? QColor(0x10, 0x20, 0x30) : what == 11 ? QColor(0xff, 0xfe, 0) : QColor(1, 2, 3);
        });
        t.feed(output);
        QCOMPARE(sent, expected);
        QTest::qWait(60);
        QCOMPARE(sent, expected);
        QCOMPARE(titles, 0);
        QCOMPARE(t.rows().first(), QString());
    }
};

QTEST_MAIN(TestSequences)
#include "tst_sequences.moc"

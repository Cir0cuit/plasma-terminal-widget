// SPDX-License-Identifier: GPL-2.0-or-later
//
// The temporary files of unlimited scrollback, when they get large and when
// there is no room for them.

#include "History.h"

#include <QStorageInfo>
#include <QtTest>

#include <csignal>
#include <sys/resource.h>
#include <unistd.h>

using namespace Konsole;

// The private members that hold the length of a file, so that a test can jump
// to a large one without writing it: an explicit instantiation may name them.
template<auto Member, typename Tag>
struct Reveal {
    friend auto reveal(Tag)
    {
        return Member;
    }
};
struct CellsTag {
    friend auto reveal(CellsTag);
};
struct LengthTag {
    friend auto reveal(LengthTag);
};
template struct Reveal<&HistoryScrollFile::cells, CellsTag>;
template struct Reveal<&HistoryFile::length, LengthTag>;

class TestScrollFile : public QObject
{
    Q_OBJECT

private:
    static void add(HistoryScroll &history, const QString &text, bool wrapped = false)
    {
        QVector<Character> line;
        for (QChar c : text)
            line << Character(c.unicode());
        history.addCellsVector(line);
        history.addLine(wrapped);
    }

    static QString text(HistoryScroll &history, int line)
    {
        QVector<Character> cells(history.getLineLen(line));
        history.getCells(line, 0, cells.size(), cells);
        QString result;
        for (const Character &cell : cells)
            result += cell.character;
        return result;
    }

private Q_SLOTS:
    void keepsLinesBeyondTwoGigabytes()
    {
        const QStorageInfo disk(QDir::tempPath());
        if (disk.bytesAvailable() < qint64(5) << 30)
            QSKIP("needs 5 GB free in the temporary folder");

        HistoryScrollFile history{QString()};
        add(history, QStringLiteral("first"));
        // the file gets a hole, which takes no room on the disk
        const qint64 limit = std::numeric_limits<int>::max();
        qint64 length = limit - limit % qint64(sizeof(Character)) - 5 * qint64(sizeof(Character));
        (history.*reveal(CellsTag())).*reveal(LengthTag()) = length;
        history.addLine();
        for (int i = 0; i < 100; ++i)
            add(history, QStringLiteral("line %1").arg(i), i % 2);

        QCOMPARE(history.getLines(), 102);
        // by reading, and mapped into memory after many reads
        for (int round = 0; round < 30; ++round) {
            QCOMPARE(text(history, 0), QStringLiteral("first"));
            for (int i = 0; i < 100; ++i) {
                QCOMPARE(text(history, i + 2), QStringLiteral("line %1").arg(i));
                QCOMPARE(history.isWrappedLine(i + 2), bool(i % 2));
            }
        }
        add(history, QStringLiteral("last"));
        QCOMPARE(text(history, 102), QStringLiteral("last"));
    }

    // A full disk: no half entries, and one message instead of one per line
    void fullDisk()
    {
        signal(SIGXFSZ, SIG_IGN);
        rlimit before;
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);

        QTemporaryFile messages;
        QVERIFY(messages.open());
        fflush(stderr);
        const int realStderr = dup(STDERR_FILENO);
        dup2(messages.handle(), STDERR_FILENO);

        HistoryScrollFile history{QString()};
        // no multiple of the size of a cell or of an entry
        const rlimit small{10003, before.rlim_max};
        setrlimit(RLIMIT_FSIZE, &small);
        for (int i = 0; i < 3000; ++i)
            add(history, QStringLiteral("line %1").arg(i));
        setrlimit(RLIMIT_FSIZE, &before);
        add(history, QStringLiteral("after"));
        fflush(stderr);
        dup2(realStderr, STDERR_FILENO);
        close(realStderr);

        QCOMPARE(text(history, 0), QStringLiteral("line 0"));
        QCOMPARE(text(history, 50), QStringLiteral("line 50"));
        const int lines = history.getLines();
        QVERIFY(lines > 1000);
        for (int i = 0; i < lines - 1; ++i) {
            const QString stored = text(history, i);
            QVERIFY2(stored.isEmpty() || stored == QStringLiteral("line %1").arg(i), qPrintable(stored));
        }
        QVERIFY(text(history, lines - 1).endsWith(QStringLiteral("after")));
        messages.seek(0);
        const int count = messages.readAll().count('\n');
        QVERIFY2(count >= 1 && count <= 3, qPrintable(QString::number(count)));
    }

    void readsNothingBeyondTheEnd()
    {
        HistoryFile file;
        const unsigned char bytes[] = {1, 2, 3, 4};
        file.add(bytes, 4);
        for (int i = 0; i < 1100; ++i) { // until it is mapped
            unsigned char read[] = {9, 9, 9, 9};
            file.get(read, 4, 2);
            QCOMPARE(int(read[0]) + read[1] + read[2] + read[3], 0);
            file.get(read, 4, 0);
            QCOMPARE(int(read[3]), 4);
        }
    }
};

QTEST_GUILESS_MAIN(TestScrollFile)
#include "tst_scrollfile.moc"

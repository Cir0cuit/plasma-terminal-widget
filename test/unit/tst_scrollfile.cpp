// SPDX-License-Identifier: GPL-2.0-or-later
//
// The temporary files of unlimited scrollback, when they get large and when
// there is no room for them.

#include "TerminalSession.h"
#include "terminalfixture.h"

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
struct HistoryTag {
    friend auto reveal(HistoryTag);
};
template struct Reveal<&HistoryScrollFile::cells, CellsTag>;
template struct Reveal<&HistoryFile::length, LengthTag>;
template struct Reveal<&Screen::history, HistoryTag>;

constexpr qint64 TwoGigabytes = std::numeric_limits<int>::max();

// Moves the end of the text to so many cells before 2 GB. The file gets a
// hole, which takes no room.
void fillUpTo(HistoryScrollFile &history, int cellsLeft)
{
    (history.*reveal(CellsTag())).*reveal(LengthTag()) = (TwoGigabytes / qint64(sizeof(Character)) - cellsLeft) * qint64(sizeof(Character));
}

// The folder for temporary files, for one test
class TemporaryFolder
{
public:
    explicit TemporaryFolder(const QString &path)
        : m_before(qgetenv("TMPDIR"))
        , m_wasSet(qEnvironmentVariableIsSet("TMPDIR"))
    {
        qputenv("TMPDIR", QFile::encodeName(path));
    }
    ~TemporaryFolder()
    {
        if (m_wasSet)
            qputenv("TMPDIR", m_before);
        else
            qunsetenv("TMPDIR");
    }

private:
    Q_DISABLE_COPY(TemporaryFolder)
    const QByteArray m_before;
    const bool m_wasSet;
};

const QString MemoryFolder = QStringLiteral("/dev/shm");

bool isInMemory(const QString &folder)
{
    return QStorageInfo(folder).fileSystemType() == "tmpfs";
}

// What is printed to stderr while it exists
class Messages
{
public:
    Messages()
        : m_realStderr(dup(STDERR_FILENO))
    {
        fflush(stderr);
        if (m_file.open())
            dup2(m_file.handle(), STDERR_FILENO);
    }
    ~Messages()
    {
        restore();
    }
    int count()
    {
        restore();
        m_file.seek(0);
        return m_file.readAll().count('\n');
    }

private:
    Q_DISABLE_COPY(Messages)
    void restore()
    {
        if (m_realStderr < 0)
            return;
        fflush(stderr);
        dup2(m_realStderr, STDERR_FILENO);
        close(m_realStderr);
        m_realStderr = -1;
    }
    QTemporaryFile m_file;
    int m_realStderr;
};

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
        // the build folder, since the one for temporary files is often in memory
        const QString folder = QCoreApplication::applicationDirPath();
        if (isInMemory(folder) || QStorageInfo(folder).bytesAvailable() < qint64(5) << 30)
            QSKIP("needs a build folder on a disk with 5 GB free");
        const TemporaryFolder temporary(folder);

        HistoryScrollFile history{QString()};
        add(history, QStringLiteral("first"));
        fillUpTo(history, 5);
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

    // A tmpfs is memory: all files of a history together stay below 2 GB there.
    void stopsAtTwoGigabytesInMemory()
    {
        if (!isInMemory(MemoryFolder))
            QSKIP("needs a tmpfs at /dev/shm");
        const TemporaryFolder temporary(MemoryFolder);

        Messages messages;
        HistoryScrollFile history{QString()};
        add(history, QStringLiteral("first"));
        fillUpTo(history, 100);
        history.addLine(); // ends the line with the hole
        int kept = 0;
        for (int i = 0; i < 1000; ++i) {
            const int before = history.getLines();
            add(history, QStringLiteral("line %1").arg(i, 3, 10, QLatin1Char('0')), i % 2);
            if (history.getLines() == before)
                break;
            ++kept;
        }
        QVERIFY2(kept > 5 && kept <= 12, qPrintable(QString::number(kept)));

        // From there on nothing is added, neither a short nor an empty line
        // that would still fit.
        const int lines = history.getLines();
        for (int i = 0; i < 1000; ++i) {
            add(history, QString());
            add(history, QStringLiteral("x"));
        }
        QCOMPARE(history.getLines(), lines);
        QCOMPARE(lines, kept + 2);
        for (int round = 0; round < 200; ++round) { // read, and later mapped
            QCOMPARE(text(history, 0), QStringLiteral("first"));
            for (int i = 0; i < kept; ++i) {
                QCOMPARE(text(history, i + 2), QStringLiteral("line %1").arg(i, 3, 10, QLatin1Char('0')));
                QCOMPARE(history.isWrappedLine(i + 2), bool(i % 2));
            }
        }
        const int printed = messages.count();
        QVERIFY2(printed <= 1, qPrintable(QString::number(printed)));
    }

    // The screen goes on when the scrollback takes no more lines. What is
    // there stays where it is, for a reader who has scrolled up and for a
    // selection; it is not the oldest line that is lost, as in other kinds.
    void newestOutputWhenFull()
    {
        if (!isInMemory(MemoryFolder))
            QSKIP("needs a tmpfs at /dev/shm");
        const TemporaryFolder temporary(MemoryFolder);

        TerminalFixture t(20, 4, 0);
        t.emulation.setHistory(HistoryTypeFile());
        for (int i = 0; i < 50; ++i)
            t.feed("old " + QByteArray::number(i) + "\r\n");
        Screen *screen = t.window->screen();
        auto *history = dynamic_cast<HistoryScrollFile *>((screen->*reveal(HistoryTag())).get());
        QVERIFY(history);
        const int lines = history->getLines();
        QCOMPARE(lines, 47);
        fillUpTo(*history, 0);

        Messages messages;
        for (int i = 0; i < 3000; ++i)
            t.feed("new " + QByteArray::number(i) + "\r\n");
        QCOMPARE(t.rows(), (QStringList{QStringLiteral("new 2997"), QStringLiteral("new 2998"), QStringLiteral("new 2999"), QString()}));
        QCOMPARE(history->getLines(), lines);
        QVERIFY(t.window->atEndOfOutput());

        t.window->setTrackOutput(false);
        t.window->scrollTo(10);
        t.window->setSelectionStart(0, 1, false);
        t.window->setSelectionEnd(5, 2);
        const QStringList shown{QStringLiteral("old 10"), QStringLiteral("old 11"), QStringLiteral("old 12"), QStringLiteral("old 13")};
        QCOMPARE(t.rows(), shown);
        QCOMPARE(t.window->selectedText(true), QStringLiteral("old 11\nold 12"));
        for (int i = 0; i < 100; ++i)
            t.feed("more " + QByteArray::number(i) + "\r\n");
        QCOMPARE(t.rows(), shown);
        QCOMPARE(t.window->selectedText(true), QStringLiteral("old 11\nold 12"));

        // A selection on the screen moves up with its text and ends with it.
        t.window->setTrackOutput(true);
        t.feed("\r\n");
        QCOMPARE(t.rows().at(0), QStringLiteral("more 98"));
        t.window->setSelectionStart(0, 1, false);
        t.window->setSelectionEnd(6, 1);
        QCOMPARE(t.window->selectedText(true), QStringLiteral("more 99"));
        t.feed("\r\n");
        QCOMPARE(t.window->selectedText(true), QStringLiteral("more 99"));
        t.feed("\r\n");
        QVERIFY(!screen->hasSelection());

        // and nothing is lost of the screen in another size
        t.feed("a\r\nb\r\nc\r\nd");
        t.resize(30, 3);
        QCOMPARE(t.rows(), (QStringList{QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));
        t.resize(10, 5);
        QCOMPARE(t.rows().mid(0, 3), (QStringList{QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));
        const int printed = messages.count();
        QVERIFY2(printed <= 1, qPrintable(QString::number(printed)));
    }

    // A full disk: no half entries, and one message instead of one per line
    void fullDisk()
    {
        signal(SIGXFSZ, SIG_IGN);
        rlimit before;
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);

        Messages messages;
        HistoryScrollFile history{QString()};
        // no multiple of the size of a cell or of an entry
        const rlimit small{10003, before.rlim_max};
        setrlimit(RLIMIT_FSIZE, &small);
        for (int i = 0; i < 3000; ++i)
            add(history, QStringLiteral("line %1").arg(i));
        setrlimit(RLIMIT_FSIZE, &before);
        add(history, QStringLiteral("after"));
        const int count = messages.count();

        QCOMPARE(text(history, 0), QStringLiteral("line 0"));
        QCOMPARE(text(history, 50), QStringLiteral("line 50"));
        const int lines = history.getLines();
        QVERIFY(lines > 1000);
        for (int i = 0; i < lines - 1; ++i) {
            const QString stored = text(history, i);
            QVERIFY2(stored.isEmpty() || stored == QStringLiteral("line %1").arg(i), qPrintable(stored));
        }
        QVERIFY(text(history, lines - 1).endsWith(QStringLiteral("after")));
        QVERIFY2(count >= 1 && count <= 3, qPrintable(QString::number(count)));
    }

    // As the settings page does it: no scrollback first, then unlimited.
    void unlimitedAfterNone()
    {
        TerminalSession session;
        session.setHistorySize(0);
        QCOMPARE(session.historySize(), 0);
        session.setHistorySize(-1);
        QCOMPARE(session.historySize(), -1);
        session.setHistorySize(5);
        QCOMPARE(session.historySize(), 5);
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

QTEST_MAIN(TestScrollFile)
#include "tst_scrollfile.moc"

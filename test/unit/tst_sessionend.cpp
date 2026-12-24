// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ending a session must not hold up the program it runs in, which is
// plasmashell, and must not leave the shell behind either.

#include "Emulation.h"
#include "Session.h"
#include "TerminalDisplay.h"
#include "TerminalSession.h"

#include <QtTest>

#include <csignal>
#include <cstdio>
#include <memory>

namespace
{
const QString ignoresHangup = QStringLiteral("trap '' HUP; echo > ready; while :; do sleep 0.1; done");

// Generous for a busy machine, and far below the 30 s of a QProcess wait.
constexpr int promptly = 3000;
// The grace period of Pty::release() and some time to spare.
constexpr int afterGrace = 20000;

// A zombie has ended: where nothing collects orphans, as in many containers,
// it stays in the process list.
bool isAlive(int pid)
{
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!statFile.open(QIODevice::ReadOnly)) {
        return false;
    }
    // PID (NAME) STATE ...
    const QByteArray fields = statFile.readAll();
    const char state = fields.mid(fields.lastIndexOf(')') + 2, 1).append('X').at(0);
    return state != 'Z' && state != 'X';
}

std::unique_ptr<TerminalSession> startSession(const QString &dir, const QString &program, const QStringList &args)
{
    auto session = std::make_unique<TerminalSession>();
    session->setEnvironment({QStringLiteral("HOME=") + dir, QStringLiteral("TERM=xterm-256color")});
    session->setInitialWorkingDirectory(dir);
    session->setShellProgram(program);
    session->setArgs(args);
    session->startShellProgram();
    return session;
}

std::unique_ptr<TerminalSession> startScript(const QString &dir, const QString &script)
{
    return startSession(dir, QStringLiteral("/bin/sh"), {QStringLiteral("-c"), script});
}

// What programQuits() runs: one session with a shell that ignores the hang-up.
int quitWithSession(const QString &mode, const QString &dir)
{
    auto session = startScript(dir, ignoresHangup);
    while (!QFile::exists(dir + QLatin1String("/ready"))) {
        QTest::qWait(20);
    }
    printf("%d\n", session->getShellPID());
    fflush(stdout);
    if (mode == QLatin1String("--quit-later")) {
        session.reset();
        QTest::qWait(300);
    } else if (mode == QLatin1String("--quit-early")) {
        [[maybe_unused]] auto *neverDestroyed = session.release();
    }
    return 0;
}
}

class TestSessionEnd : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_dir;

    QString path(const char *name) const
    {
        return m_dir->filePath(QLatin1String(name));
    }

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
    }

    void ignoredHangup()
    {
        auto session = startScript(m_dir->path(), ignoresHangup);
        const int pid = session->getShellPID();
        QVERIFY(pid > 0);
        QTRY_VERIFY(QFile::exists(path("ready")));

        QElapsedTimer timer;
        timer.start();
        session.reset();
        QVERIFY2(timer.elapsed() < promptly, qPrintable(QString::number(timer.elapsed())));
        QTRY_VERIFY_WITH_TIMEOUT(!isAlive(pid), afterGrace);
    }

    // The shell's own clean-up still runs to its end. A second hang-up would
    // end an interactive bash in the middle of it.
    void bashExitTrap()
    {
        const QString bash = QStandardPaths::findExecutable(QStringLiteral("bash"));
        if (bash.isEmpty()) {
            QSKIP("bash is not installed");
        }
        auto session = startSession(m_dir->path(), bash, {QStringLiteral("--norc"), QStringLiteral("-i")});
        const int pid = session->getShellPID();
        session->sendText(QStringLiteral("trap 'echo > begun; sleep 1; echo > done' EXIT; echo > ready\n"));
        QTRY_VERIFY(QFile::exists(path("ready")));

        QElapsedTimer timer;
        timer.start();
        session.reset();
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        QTRY_VERIFY(!isAlive(pid));
        QVERIFY(QFile::exists(path("begun")));
        QVERIFY(QFile::exists(path("done")));
    }

    // The same in a script that handles the hang-up itself.
    void slowHangupTrap()
    {
        auto session = startScript(m_dir->path(),
                                   QStringLiteral("trap 'for i in 1 2 3 4 5 6 7 8 9 10; do sleep 0.2; done; echo > done; exit' HUP; echo > ready; "
                                                  "while :; do sleep 0.1; done"));
        const int pid = session->getShellPID();
        QTRY_VERIFY(QFile::exists(path("ready")));

        QElapsedTimer timer;
        timer.start();
        session.reset();
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        QTRY_VERIFY(!isAlive(pid));
        QVERIFY(QFile::exists(path("done")));
    }

    // fish cannot leave while its own output is stuck in a terminal nobody reads.
    void fishWithOutput()
    {
        const QString fish = QStandardPaths::findExecutable(QStringLiteral("fish"));
        if (fish.isEmpty()) {
            QSKIP("fish is not installed");
        }
        auto session = startSession(m_dir->path(), fish, {QStringLiteral("--no-config")});
        const int pid = session->getShellPID();
        session->sendText(QStringLiteral("echo > ready; yes\n"));
        QTRY_VERIFY(QFile::exists(path("ready")));
        QTest::qWait(500);

        QElapsedTimer timer;
        timer.start();
        session.reset();
        QVERIFY2(timer.elapsed() < promptly, qPrintable(QString::number(timer.elapsed())));
        QTRY_VERIFY(!isAlive(pid));
    }

    void bashSavesItsHistory()
    {
        const QString bash = QStandardPaths::findExecutable(QStringLiteral("bash"));
        if (bash.isEmpty()) {
            QSKIP("bash is not installed");
        }
        auto session = startSession(m_dir->path(), bash, {QStringLiteral("--norc"), QStringLiteral("-i")});
        const int pid = session->getShellPID();
        session->sendText(QStringLiteral("HISTFILE=history; echo > ready\n"));
        QTRY_VERIFY(QFile::exists(path("ready")));
        session.reset();
        QTRY_VERIFY(!isAlive(pid));
        QVERIFY(QFile::exists(path("history")));
    }

    void finishedIsReported()
    {
        auto session = startScript(m_dir->path(), QStringLiteral("exit 3"));
        QSignalSpy finished(session.get(), &TerminalSession::finished);
        QTRY_COMPARE(finished.count(), 1);

        // The same object can start another shell.
        session->setArgs({QStringLiteral("-c"), QStringLiteral("echo > again")});
        session->startShellProgram();
        QTRY_COMPARE(finished.count(), 2);
        QVERIFY(QFile::exists(path("again")));
    }

    // A signal is only sent; what the program does with it is its own affair.
    void signalDoesNotWait()
    {
        auto session = startScript(m_dir->path(), QStringLiteral("trap 'sleep 2; exit' HUP; echo > ready; while :; do sleep 0.1; done"));
        QSignalSpy finished(session.get(), &TerminalSession::finished);
        QTRY_VERIFY(QFile::exists(path("ready")));

        QElapsedTimer timer;
        timer.start();
        QVERIFY(session->sendSignal(SIGHUP));
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(finished.count(), 0);
        QTRY_COMPARE(finished.count(), 1);
    }

    void destroyedSessionStaysSilent()
    {
        auto session = startScript(m_dir->path(), QStringLiteral("echo > ready; sleep 60"));
        const int pid = session->getShellPID();
        int finished = 0;
        connect(session.get(), &TerminalSession::finished, this, [&finished] {
            ++finished;
        });
        QTRY_VERIFY(QFile::exists(path("ready")));
        session.reset();
        QTRY_VERIFY(!isAlive(pid));
        QCOMPARE(finished, 0);
    }

    // The program ends together with its session, a moment after it, or
    // without destroying it. All at once, as each waits for the grace period.
    // The view can go first, when a widget is removed or its page is rebuilt.
    void viewGoesFirst()
    {
        Konsole::Session session;
        session.setKeyBindings(QString());
        auto view = std::make_unique<Konsole::TerminalDisplay>();
        session.setView(view.get());
        QCOMPARE(session.view(), view.get());
        view.reset();
        QCOMPARE(session.view(), nullptr);

        // both read the size and the colors of the view
        session.emulation()->setImageSize(10, 40);
        session.setProgram(QStringLiteral("/bin/sh"));
        session.setInitialWorkingDirectory(m_dir->path());
        session.setArguments({QStringLiteral("-c"), QStringLiteral("echo > ready")});
        session.run();
        QTRY_VERIFY(QFile::exists(path("ready")));

        // and another one can take its place
        view = std::make_unique<Konsole::TerminalDisplay>();
        session.setView(view.get());
        QCOMPARE(session.view(), view.get());
    }

    void programQuits()
    {
        const QStringList modes{QStringLiteral("--quit"), QStringLiteral("--quit-later"), QStringLiteral("--quit-early")};
        QList<int> pids;
        for (const QString &mode : modes) {
            QVERIFY(QFile::remove(path("ready")) || pids.isEmpty());
            QProcess program;
            program.setProcessChannelMode(QProcess::ForwardedErrorChannel);
            program.start(QCoreApplication::applicationFilePath(), {mode, m_dir->path()});
            QVERIFY(program.waitForReadyRead(10000));
            pids << program.readLine().trimmed().toInt();
            QVERIFY(pids.constLast() > 0);

            QElapsedTimer timer;
            timer.start();
            QTRY_COMPARE_WITH_TIMEOUT(program.state(), QProcess::NotRunning, afterGrace);
            QVERIFY2(timer.elapsed() < promptly, qPrintable(QStringLiteral("%1: %2").arg(mode).arg(timer.elapsed())));
            QCOMPARE(program.exitStatus(), QProcess::NormalExit);
        }
        for (const int pid : std::as_const(pids)) {
            QTRY_VERIFY_WITH_TIMEOUT(!isAlive(pid), afterGrace);
        }
    }
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    if (argc == 3 && qstrncmp(argv[1], "--quit", 6) == 0) {
        return quitWithSession(QString::fromLatin1(argv[1]), QString::fromLocal8Bit(argv[2]));
    }
    TestSessionEnd test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_sessionend.moc"

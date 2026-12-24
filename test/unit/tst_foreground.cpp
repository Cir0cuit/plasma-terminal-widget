// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which program and which folder a terminal reports.

#include "TerminalSession.h"

#include <QtTest>

#include <memory>

class TestForeground : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<TerminalSession> m_session;

    QString folder(const char *name) const
    {
        return QFileInfo(m_dir->path()).canonicalFilePath() + QLatin1Char('/') + QLatin1String(name);
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("bash")).isEmpty()) {
            QSKIP("bash is not installed");
        }
    }

    // An interactive bash, so every command line is a job of its own.
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        QVERIFY(QDir(m_dir->path()).mkdir(QStringLiteral("work")));

        m_session = std::make_unique<TerminalSession>();
        m_session->setEnvironment({QStringLiteral("HOME=") + m_dir->path(), QStringLiteral("HISTFILE=")});
        m_session->setInitialWorkingDirectory(m_dir->path());
        m_session->setShellProgram(QStandardPaths::findExecutable(QStringLiteral("bash")));
        m_session->setArgs({QStringLiteral("--norc"), QStringLiteral("-i")});
        m_session->startShellProgram();
        m_session->sendText(QStringLiteral("cd work\n"));
        QTRY_COMPARE(m_session->currentDir(), folder("work"));
        QCOMPARE(m_session->foregroundProcessName(), QStringLiteral("bash"));
    }

    void cleanup()
    {
        m_session.reset();
    }

    void ordinaryProgram()
    {
        m_session->sendText(QStringLiteral("(cd / && exec sleep 30)\n"));
        QTRY_COMPARE(m_session->foregroundProcessName(), QStringLiteral("sleep"));
        QCOMPARE(m_session->currentDir(), QStringLiteral("/"));
    }

    // The first program, which gives the group its number, is gone.
    void pipelineWithoutItsFirstProgram()
    {
        m_session->sendText(QStringLiteral("true | (cd / && exec sleep 30)\n"));
        QTRY_COMPARE(m_session->foregroundProcessName(), QStringLiteral("sleep"));
        QCOMPARE(m_session->currentDir(), QStringLiteral("/"));
    }

    void pipelineLosesItsFirstProgram()
    {
        m_session->sendText(QStringLiteral("sleep 1 | tail -f /dev/null -\n"));
        QTRY_COMPARE(m_session->foregroundProcessName(), QStringLiteral("sleep"));
        QTRY_COMPARE(m_session->foregroundProcessName(), QStringLiteral("tail"));
        QCOMPARE(m_session->currentDir(), folder("work"));
    }

    // The kernel hides the folder of a program whose file the user may not
    // read, as it hides the folder of a program that runs as root.
    void hiddenFolder_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("shell") << QString() << QByteArray("work");
        QTest::newRow("shell inside the shell") << QStringLiteral("bash --norc -i\ncd ..; mkdir inner; cd inner\n") << QByteArray("inner");
    }

    void hiddenFolder()
    {
        QFETCH(QString, before);
        QFETCH(QByteArray, expected);
        m_session->sendText(before);
        QTRY_COMPARE(m_session->currentDir(), folder(expected.constData()));
        m_session->sendText(QStringLiteral("cp \"$(command -v bash)\" hidden; chmod 111 hidden; ./hidden -c 'read x'\n"));
        QTRY_COMPARE(m_session->foregroundProcessName(), QStringLiteral("hidden"));
        QCOMPARE(m_session->currentDir(), folder(expected.constData()));
    }

    void removedFolder()
    {
        m_session->sendText(QStringLiteral("mkdir gone; cd gone; rmdir ../gone\n"));
        QTRY_VERIFY(m_session->currentDir().contains(QLatin1String("gone")));
        QTRY_VERIFY(!QFileInfo::exists(folder("work/gone")));
        QCOMPARE(m_session->currentDir(), folder("work/gone"));
    }

    void folderNamedDeleted()
    {
        m_session->sendText(QStringLiteral("mkdir 'x (deleted)'; cd 'x (deleted)'\n"));
        QTRY_COMPARE(m_session->currentDir(), folder("work/x (deleted)"));
    }

    void nothingRuns()
    {
        QSignalSpy finished(m_session.get(), &TerminalSession::finished);
        m_session->sendText(QStringLiteral("exit\n"));
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(m_session->foregroundProcessName(), QString());
        QCOMPARE(m_session->currentDir(), QString());
    }
};

QTEST_MAIN(TestForeground)
#include "tst_foreground.moc"

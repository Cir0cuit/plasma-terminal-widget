// SPDX-License-Identifier: GPL-2.0-or-later
//
// The request that moves a shell into a systemd scope of its own, sent to a
// stand-in for systemd on a private bus.

#include "TerminalSession.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QtTest>

#include <memory>

class FakeSystemd : public QDBusVirtualObject
{
public:
    QList<QDBusMessage> calls;

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &) override
    {
        calls << message;
        return true;
    }
    QString introspect(const QString &) const override
    {
        return {};
    }
};

class TestSystemdScope : public QObject
{
    Q_OBJECT

private:
    QProcess m_daemon;

    static std::unique_ptr<TerminalSession> startShell()
    {
        auto session = std::make_unique<TerminalSession>();
        session->setInitialWorkingDirectory(QStringLiteral("/"));
        session->setShellProgram(QStringLiteral("/bin/sh"));
        session->setArgs({QStringLiteral("-c"), QStringLiteral("sleep 60")});
        session->startShellProgram();
        return session;
    }

private Q_SLOTS:
    void initTestCase()
    {
        const QString daemon = QStandardPaths::findExecutable(QStringLiteral("dbus-daemon"));
        if (daemon.isEmpty()) {
            QSKIP("dbus-daemon is not installed");
        }
        m_daemon.start(daemon, {QStringLiteral("--session"), QStringLiteral("--nofork"), QStringLiteral("--print-address")});
        QVERIFY(m_daemon.waitForReadyRead(10000));
        // Before anything asks for the session bus.
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_daemon.readLine().trimmed());
        QVERIFY(QDBusConnection::sessionBus().isConnected());
    }

    void cleanupTestCase()
    {
        m_daemon.kill();
        m_daemon.waitForFinished();
    }

    void withoutSystemd()
    {
        auto session = startShell();
        QVERIFY(session->getShellPID() > 0);
        QTest::qWait(100);
        QVERIFY(QDBusConnection::sessionBus().isConnected());
    }

    void asksForAScope()
    {
        FakeSystemd systemd;
        QDBusConnection bus = QDBusConnection::connectToBus(QString::fromLocal8Bit(qgetenv("DBUS_SESSION_BUS_ADDRESS")), QStringLiteral("systemd"));
        QVERIFY(bus.registerVirtualObject(QStringLiteral("/org/freedesktop/systemd1"), &systemd));
        QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.systemd1")));

        auto session = startShell();
        const uint pid = session->getShellPID();
        QTRY_COMPARE(systemd.calls.count(), 1);

        const QDBusMessage call = systemd.calls.constFirst();
        QCOMPARE(call.interface(), QStringLiteral("org.freedesktop.systemd1.Manager"));
        QCOMPARE(call.member(), QStringLiteral("StartTransientUnit"));
        QCOMPARE(call.signature(), QStringLiteral("ssa(sv)a(sa(sv))"));
        QCOMPARE(call.arguments().at(0).toString(), QStringLiteral("plasmaterminal-%1.scope").arg(pid));

        QVariantMap properties;
        const auto argument = call.arguments().at(2).value<QDBusArgument>();
        argument.beginArray();
        while (!argument.atEnd()) {
            QString name;
            QVariant value;
            argument.beginStructure();
            argument >> name >> value;
            argument.endStructure();
            properties.insert(name, value);
        }
        argument.endArray();
        QCOMPARE(qdbus_cast<QList<uint>>(properties.value(QStringLiteral("PIDs"))), QList<uint>{pid});
        QCOMPARE(properties.value(QStringLiteral("Slice")).toString(), QStringLiteral("app.slice"));
        QCOMPARE(properties.value(QStringLiteral("OOMPolicy")).toString(), QStringLiteral("continue"));

        QDBusConnection::disconnectFromBus(QStringLiteral("systemd"));
    }
};

QTEST_MAIN(TestSystemdScope)
#include "tst_systemdscope.moc"

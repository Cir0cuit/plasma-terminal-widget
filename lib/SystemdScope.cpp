// SPDX-License-Identifier: GPL-2.0-or-later
//
// Not part of the vendored code.

#include "SystemdScope.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusVariant>
#include <QList>
#include <QString>

// The types of org.freedesktop.systemd1.Manager.StartTransientUnit().
struct SystemdProperty {
    QString name;
    QDBusVariant value;
};
struct SystemdAuxUnit {
    QString name;
    QList<SystemdProperty> properties;
};
Q_DECLARE_METATYPE(SystemdProperty)
Q_DECLARE_METATYPE(SystemdAuxUnit)

static QDBusArgument &operator<<(QDBusArgument &argument, const SystemdProperty &property)
{
    argument.beginStructure();
    argument << property.name << property.value;
    argument.endStructure();
    return argument;
}

static const QDBusArgument &operator>>(const QDBusArgument &argument, SystemdProperty &property)
{
    argument.beginStructure();
    argument >> property.name >> property.value;
    argument.endStructure();
    return argument;
}

static QDBusArgument &operator<<(QDBusArgument &argument, const SystemdAuxUnit &unit)
{
    argument.beginStructure();
    argument << unit.name << unit.properties;
    argument.endStructure();
    return argument;
}

static const QDBusArgument &operator>>(const QDBusArgument &argument, SystemdAuxUnit &unit)
{
    argument.beginStructure();
    argument >> unit.name >> unit.properties;
    argument.endStructure();
    return argument;
}

void Konsole::moveToSystemdScope(qint64 pid)
{
    if (pid <= 0) {
        return;
    }
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }

    [[maybe_unused]] static const bool registered = [] {
        qDBusRegisterMetaType<SystemdProperty>();
        qDBusRegisterMetaType<QList<SystemdProperty>>();
        qDBusRegisterMetaType<SystemdAuxUnit>();
        qDBusRegisterMetaType<QList<SystemdAuxUnit>>();
        return true;
    }();

    const auto property = [](const char *name, const QVariant &value) {
        return SystemdProperty{QString::fromLatin1(name), QDBusVariant(value)};
    };
    const QList<SystemdProperty> properties{
        property("Description", QStringLiteral("Plasma Terminal shell")),
        property("Slice", QStringLiteral("app.slice")),
        property("PIDs", QVariant::fromValue(QList<uint>{static_cast<uint>(pid)})),
        // The kernel's victim ends, and the rest of the terminal goes on.
        property("OOMPolicy", QStringLiteral("continue")),
        // Logging out ends the scope, as it ends plasmashell's service.
        property("PartOf", QStringList{QStringLiteral("graphical-session.target")}),
        property("TimeoutStopUSec", QVariant::fromValue<qulonglong>(10'000'000)),
        // A scope that failed does not stay in the list of units.
        property("CollectMode", QStringLiteral("inactive-or-failed")),
    };

    // No "app-" at the start of the name: desktop portals read an application
    // id with a .desktop file from such a unit, and the widget has none.
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.systemd1"),
                                                       QStringLiteral("/org/freedesktop/systemd1"),
                                                       QStringLiteral("org.freedesktop.systemd1.Manager"),
                                                       QStringLiteral("StartTransientUnit"));
    call.setAutoStartService(false);
    call << QStringLiteral("plasmaterminal-%1.scope").arg(pid) << QStringLiteral("fail") << QVariant::fromValue(properties)
         << QVariant::fromValue(QList<SystemdAuxUnit>());
    // Sent without waiting for an answer: if it fails, the process stays
    // where it is.
    bus.send(call);
}

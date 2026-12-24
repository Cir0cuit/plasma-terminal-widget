// SPDX-License-Identifier: GPL-2.0-or-later
//
// Not part of the vendored code.

#pragma once

#include <QtTypes>

namespace Konsole
{
/**
 * Asks the user's systemd to move a process that has just been started, and
 * so everything it starts, out of this program's unit into a scope of its own.
 * What runs in the terminal then survives a restart of plasmashell if it
 * survives the hang-up, and running out of memory there does not make systemd
 * stop plasmashell.
 *
 * Returns at once. Without a session bus or systemd, nothing happens.
 */
void moveToSystemdScope(qint64 pid);
}

// SPDX-License-Identifier: GPL-2.0-or-later
//
// Not part of the vendored code; it replaces Konsole's Filter classes.

#pragma once

#include <QPoint>
#include <QString>

#include <functional>
#include <vector>

#include "Character.h"

namespace Konsole
{
/** An address in the text of a terminal: http://, https:// or mailto: */
struct Link {
    /** As it is shown, without anything added or changed. Empty if there is no link. */
    QString address;
    /** The first and the last cell: the column, and the line as the reader counts it. */
    QPoint first;
    QPoint last;

    bool isEmpty() const
    {
        return address.isEmpty();
    }
    friend bool operator==(const Link &, const Link &) = default;
};

/** Reads the cells of a line and returns whether the next line continues it, as Screen::readLine() does. */
using LineReader = std::function<bool(int line, std::vector<Character> &cells)>;

/**
 * Returns the link that covers this cell. Only the text around it is read, up
 * to the next blank or other character that cannot be in an address, so this
 * is fast however long the lines are. The link can go on in the lines above
 * and below, if they are wrapped.
 *
 * Punctuation that ends the sentence, and a bracket or quote that was opened
 * before the address, are not part of it. Neither is text that is not shown.
 */
Link linkAt(const LineReader &readLine, QPoint cell);
}

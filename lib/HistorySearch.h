/*
    SPDX-FileCopyrightText: 2013 Christian Surlykke

    SPDX-License-Identifier: GPL-2.0-or-later

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
    02110-1301  USA.
*/
#ifndef TASK_H
#define TASK_H

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QStringMatcher>
#include <QTimer>

#include <vector>

#include "Character.h"

namespace Konsole
{
class Screen;
class ScreenWindow;
}

/**
 * (patched) Rewritten: it looks for literal text instead of a regular
 * expression, and in portions, so that a long scrollback does not stop
 * everything else in plasmashell. Lines that arrive or are dropped in between
 * do not confuse it.
 *
 * A position is a cell: the column, and the line counted from the start of the
 * scrollback. Text that is wrapped at the right edge is found as well.
 */
class HistorySearch : public QObject
{
    Q_OBJECT

public:
    enum Direction {
        /** The match nearest to the end of what the window shows, going up. */
        FromWindow,
        /** The one above the selected text, or above the end of the window if that text is not visible. */
        Up,
        /** The one below the selected text, or below the start of the window. */
        Down,
    };

    /** A new portion begins after @p milliseconds, which leave time to draw a frame in between. */
    explicit HistorySearch(QObject *parent = nullptr, int milliseconds = 5);

    /**
     * Searches everything once, beginning again at the other end if needed.
     * Emits matchFound() or noMatchFound() once, possibly before it returns.
     * A search that is still going on is given up, unless it is the same one.
     */
    void start(Konsole::ScreenWindow *window, const QString &text, Qt::CaseSensitivity caseSensitivity, Direction direction);
    void cancel();
    bool isActive() const
    {
        return m_timer.isActive();
    }

Q_SIGNALS:
    /** The first and the last cell of the match. */
    void matchFound(QPoint first, QPoint last);
    void noMatchFound();

private:
    void begin();
    void run(int milliseconds);
    bool searchLines(int first, int end, QPoint &matchFirst, QPoint &matchLast);
    int positionInText(QPoint cell);
    QPoint cellInText(int position);

    const int m_milliseconds;
    QPointer<Konsole::ScreenWindow> m_window;
    QString m_wanted;
    Qt::CaseSensitivity m_caseSensitivity = Qt::CaseInsensitive;
    QStringMatcher m_matcher;
    Direction m_direction = Up;
    QTimer m_timer;

    // What the line numbers below refer to
    const Konsole::Screen *m_screen = nullptr;
    int m_columns = 0;
    unsigned int m_droppedLines = 0;

    // The match has to end before this cell, or going down to start there or
    // behind it. No longer after the search has begun again at the other end.
    QPoint m_origin;
    bool m_beganAgain = false;
    int m_line = 0; // where the next portion starts, going up where it ends
    int m_lineCount = 0; // lines that arrive later are not searched

    // The portion: the text, and where in it each line starts
    QString m_text;
    int m_firstLine = 0;
    std::vector<int> m_lineStarts;
    std::vector<Konsole::Character> m_cells;
};

#endif /* TASK_H */

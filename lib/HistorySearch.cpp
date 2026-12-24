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
#include "HistorySearch.h"

#include <QElapsedTimer>

#include <algorithm>

#include "Screen.h"
#include "ScreenWindow.h"

using namespace Konsole;

namespace
{
constexpr int PortionLines = 100;

int textSize(const Character &cell)
{
    if (cell.rendition & RE_EXTENDED_CHAR)
        return int(ExtendedCharTable::instance.lookupExtendedChar(cell.charSequence).size());
    return cell.character.isNull() ? 0 : 1;
}

// Makes upper and lower case the same without moving anything in the text, as
// QString::toCaseFolded() would. A QStringMatcher that ignores the case itself
// does not find characters above U+FFFF, at least in Qt 6.12.
void foldCase(QString &text)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            const char32_t folded = QChar::toCaseFolded(QChar::surrogateToUcs4(c, text.at(i + 1)));
            if (QChar::requiresSurrogates(folded)) {
                text[i] = QChar::highSurrogate(folded);
                text[i + 1] = QChar::lowSurrogate(folded);
            }
            ++i;
        } else {
            text[i] = c.toCaseFolded();
        }
    }
}
}

HistorySearch::HistorySearch(QObject *parent, int milliseconds)
    : QObject(parent)
    , m_milliseconds(milliseconds)
{
    connect(&m_timer, &QTimer::timeout, this, [this] {
        run(m_milliseconds);
    });
}

void HistorySearch::start(ScreenWindow *window, const QString &text, Qt::CaseSensitivity caseSensitivity, Direction direction)
{
    // A key that is held down must not begin a long search again and again.
    if (isActive() && window == m_window && text == m_wanted && caseSensitivity == m_caseSensitivity && direction == m_direction)
        return;

    cancel();
    if (!window || text.isEmpty())
        return;
    m_window = window;
    m_wanted = text;
    m_caseSensitivity = caseSensitivity;
    QString pattern = text;
    if (caseSensitivity == Qt::CaseInsensitive)
        foldCase(pattern);
    m_matcher.setPattern(pattern);
    m_direction = direction;
    begin();
    m_timer.start(0);
    run(2 * m_milliseconds); // enough for most scrollbacks
}

void HistorySearch::cancel()
{
    m_timer.stop();
}

void HistorySearch::begin()
{
    m_screen = m_window->screen();
    m_columns = m_screen->getColumns();
    m_droppedLines = m_screen->allDroppedLines();
    m_lineCount = m_window->lineCount();
    m_beganAgain = false;

    const int windowStart = m_window->currentLine();
    const int windowEnd = qMin(windowStart + m_window->windowLines(), m_lineCount);
    m_origin = QPoint(0, m_direction == Down ? windowStart : windowEnd);
    if (m_direction != FromWindow && m_screen->hasSelection()) {
        QPoint first;
        QPoint last;
        m_screen->getSelectionStart(first.rx(), first.ry());
        m_screen->getSelectionEnd(last.rx(), last.ry());
        if (first.y() < windowEnd && last.y() >= windowStart)
            m_origin = m_direction == Down ? last + QPoint(1, 0) : first;
    }
    m_line = m_direction == Down ? m_origin.y() : qMin(m_origin.y() + 1, m_lineCount);
}

void HistorySearch::run(int milliseconds)
{
    if (!m_window) {
        cancel();
        return;
    }

    // In between, lines can have moved up or gone, and another size or the
    // other screen, as of a full-screen program, makes all of them different.
    if (m_window->screen() != m_screen || m_screen->getColumns() != m_columns)
        begin();
    const int dropped = int(m_screen->allDroppedLines() - m_droppedLines);
    m_droppedLines += dropped;
    m_origin.ry() -= dropped;
    m_line = qMax(0, m_line - dropped);
    m_lineCount = qMin(m_lineCount - dropped, m_window->lineCount());

    QElapsedTimer time;
    time.start();
    do {
        // The lines that are left, up to where the search began. A match that
        // is there already may reach over that place, by a line per character.
        int first = m_line;
        int end = m_beganAgain ? qMin(m_origin.y() + 1, m_lineCount) : m_lineCount;
        if (m_direction != Down) {
            first = m_beganAgain ? int(qMax<qsizetype>(0, m_origin.y() - m_matcher.pattern().size())) : 0;
            end = qMin(m_line, m_lineCount);
        }

        if (first >= end) {
            if (m_beganAgain) {
                cancel();
                Q_EMIT noMatchFound();
                return;
            }
            m_beganAgain = true;
            m_line = m_direction == Down ? 0 : m_lineCount;
            continue;
        }

        if (m_direction == Down)
            m_line = end = qMin(end, first + PortionLines);
        else
            m_line = first = qMax(first, end - PortionLines);

        QPoint matchFirst;
        QPoint matchLast;
        if (searchLines(first, end, matchFirst, matchLast)) {
            cancel();
            Q_EMIT matchFound(matchFirst, matchLast);
            return;
        }
    } while (time.elapsed() < milliseconds);
}

// Looks for a match that starts in one of these lines.
bool HistorySearch::searchLines(int first, int end, QPoint &matchFirst, QPoint &matchLast)
{
    const qsizetype size = m_matcher.pattern().size();

    // A match can continue in the lines behind them, at most as many as it has
    // characters.
    m_text.resize(0);
    m_firstLine = first;
    m_lineStarts.clear();
    qsizetype startsEnd = 0; // where in the text those lines end
    bool isWrapped = false;
    for (int line = first; line < end || (isWrapped && line < end + size && m_text.size() < startsEnd + size); ++line) {
        m_lineStarts.push_back(int(m_text.size()));
        isWrapped = m_screen->readLine(line, m_cells);
        for (const Character &cell : m_cells)
            appendCharacter(m_text, cell);
        if (!isWrapped)
            m_text += u'\n';
        if (line < end)
            startsEnd = m_text.size();
    }
    if (m_caseSensitivity == Qt::CaseInsensitive)
        foldCase(m_text);

    qsizetype position = -1;
    if (m_direction == Down) {
        position = m_matcher.indexIn(m_text, m_beganAgain ? 0 : positionInText(m_origin));
    } else if (m_matcher.indexIn(m_text) >= 0) {
        qsizetype from = startsEnd - 1;
        if (!m_beganAgain)
            from = qMin(from, positionInText(m_origin) - size);
        // a negative one would count from the end
        if (from >= 0)
            position = m_text.lastIndexOf(m_matcher.pattern(), from);
    }
    if (position < 0 || position >= startsEnd)
        return false;

    matchFirst = cellInText(int(position));
    matchLast = cellInText(int(position + size - 1));
    return true;
}

// Where the text of this cell starts, or an end of the text if it is not there
int HistorySearch::positionInText(QPoint cell)
{
    const int index = cell.y() - m_firstLine;
    if (index < 0)
        return 0;
    if (index >= int(m_lineStarts.size()))
        return int(m_text.size());

    int position = m_lineStarts[index];
    m_screen->readLine(cell.y(), m_cells);
    for (int column = 0; column < qMin(cell.x(), int(m_cells.size())); ++column)
        position += textSize(m_cells[column]);
    return position;
}

QPoint HistorySearch::cellInText(int position)
{
    const auto next = std::upper_bound(m_lineStarts.cbegin(), m_lineStarts.cend(), position);
    const int index = int(next - m_lineStarts.cbegin()) - 1;
    m_screen->readLine(m_firstLine + index, m_cells);
    int end = m_lineStarts[index];
    for (int column = 0; column < int(m_cells.size()); ++column) {
        end += textSize(m_cells[column]);
        if (end > position)
            return QPoint(column, m_firstLine + index);
    }
    return QPoint(qMax(0, int(m_cells.size()) - 1), m_firstLine + index);
}

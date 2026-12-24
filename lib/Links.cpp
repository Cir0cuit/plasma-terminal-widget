// SPDX-License-Identifier: GPL-2.0-or-later

#include "Links.h"

#include <QUrl>

#include <algorithm>
#include <deque>

using namespace Konsole;

namespace
{
// A longer text without a blank is no address.
constexpr int MaxCells = 8192;

bool isAsciiLetterOrDigit(char32_t c)
{
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || (c >= U'0' && c <= U'9');
}

// Other scripts can continue an address, but not their punctuation or symbols,
// such as a full-width stop, the frame of a table or an icon.
bool canBeInAddress(char32_t c)
{
    if (c < 0x80)
        return isAsciiLetterOrDigit(c) || (c > U' ' && QStringView(u"-._~%!$&'*+,;=:@/?#()[]").contains(QChar(char16_t(c))));
    return QChar::isLetterOrNumber(c) || QChar::isMark(c);
}

bool isSecondHalf(const Character &cell)
{
    return cell.character.isNull() && !(cell.rendition & RE_EXTENDED_CHAR);
}

bool canBeInAddress(const std::vector<Character> &cells, int column)
{
    if (column > 0 && isSecondHalf(cells[column]))
        column--;
    const Character &cell = cells[column];
    if ((cell.rendition & RE_CONCEAL) || cell.foregroundColor == cell.backgroundColor)
        return false; // not visible
    if (!(cell.rendition & RE_EXTENDED_CHAR))
        return canBeInAddress(cell.character.unicode());
    const auto text = ExtendedCharTable::instance.lookupExtendedChar(cell.charSequence).toUcs4();
    return !text.isEmpty() && std::all_of(text.cbegin(), text.cend(), [](char32_t c) {
        return canBeInAddress(c);
    });
}

// The cells of one line that may belong to the address.
struct Piece {
    int line;
    int first; // column
    std::vector<Character> cells;
    bool touchesStart;
    bool touchesEnd;
};

// The cells around this column without a gap; none if the column has nothing for an address.
Piece pieceAt(int line, const std::vector<Character> &cells, int column)
{
    const int size = int(cells.size());
    if (column < 0 || column >= size || !canBeInAddress(cells, column))
        return {line, 0, {}, false, false};
    int first = column;
    while (first > 0 && canBeInAddress(cells, first - 1))
        first--;
    int end = column + 1;
    while (end < size && canBeInAddress(cells, end))
        end++;
    return {line, first, {cells.cbegin() + first, cells.cbegin() + end}, first == 0, end == size};
}

// The length of the scheme at this position, or 0.
qsizetype schemeAt(QStringView text, qsizetype position)
{
    // "git+https://" is another scheme.
    if (position > 0) {
        const char16_t before = text.at(position - 1).unicode();
        if (isAsciiLetterOrDigit(before) || before == u'+' || before == u'-' || before == u'.')
            return 0;
    }
    for (const QStringView scheme : {u"https://", u"http://", u"mailto:"}) {
        if (text.sliced(position).startsWith(scheme, Qt::CaseInsensitive))
            return scheme.size();
    }
    return 0;
}

// Where the address ends that has its scheme here.
qsizetype addressEnd(QStringView text, qsizetype start, qsizetype schemeSize)
{
    // what may enclose it, besides brackets
    const QChar before = start > 0 ? text.at(start - 1) : QChar();
    const bool isQuoted = before == u'\'';
    const bool isMarked = before == u'*' || before == u'_' || before == u'~';

    std::vector<qsizetype> brackets; // those still open
    qsizetype end = start + schemeSize;
    for (; end < text.size(); ++end) {
        const QChar c = text.at(end);
        if (c == u'(' || c == u'[') {
            brackets.push_back(end);
        } else if (c == u')' || c == u']') {
            if (brackets.empty() || text.at(brackets.back()) != (c == u')' ? u'(' : u'['))
                break;
            brackets.pop_back();
        } else if (c == u'\'' && isQuoted && (end + 1 == text.size() || !text.at(end + 1).isLetterOrNumber())) {
            break;
        }
    }
    if (!brackets.empty())
        end = brackets.front();

    while (end > start + schemeSize && (QStringView(u".,:;!?'").contains(text.at(end - 1)) || (isMarked && text.at(end - 1) == before)))
        --end;
    return end;
}

bool isComplete(const QString &address)
{
    const QUrl url(address);
    if (!url.isValid())
        return false;
    if (url.scheme() != QLatin1String("mailto"))
        return !url.host().isEmpty();
    const QString path = url.path();
    const qsizetype at = path.indexOf(u'@');
    return at > 0 && at < path.size() - 1;
}
}

Link Konsole::linkAt(const LineReader &readLine, QPoint cell)
{
    std::vector<Character> cells;
    bool continues = readLine(cell.y(), cells);
    std::deque<Piece> pieces{pieceAt(cell.y(), cells, cell.x())};
    if (pieces.front().cells.empty())
        return {};
    qsizetype size = pieces.front().cells.size();

    // A double-width character that does not fit into the last column leaves it blank.
    const auto startsWide = [](const Piece &piece) {
        return piece.touchesStart && piece.cells.size() > 1 && isSecondHalf(piece.cells[1]);
    };
    const auto isBlank = [](const Character &c) {
        return c.character == u' ' && !(c.rendition & RE_EXTENDED_CHAR);
    };

    std::vector<Character> above;
    while (pieces.front().touchesStart && size <= MaxCells) {
        const int line = pieces.front().line - 1;
        if (!readLine(line, above) || above.empty())
            break;
        int last = int(above.size()) - 1;
        if (startsWide(pieces.front()) && last > 0 && isBlank(above[last]))
            last--;
        Piece piece = pieceAt(line, above, last);
        if (piece.cells.empty())
            break;
        size += piece.cells.size();
        pieces.push_front(std::move(piece));
    }

    while (continues && size <= MaxCells) {
        const Piece &previous = pieces.back();
        const int next = previous.first + int(previous.cells.size());
        const bool endsBlank = next == int(cells.size()) - 1 && isBlank(cells[next]);
        if (!previous.touchesEnd && !endsBlank)
            break;
        const int line = previous.line + 1;
        continues = readLine(line, cells);
        Piece piece = pieceAt(line, cells, 0);
        if (piece.cells.empty() || (endsBlank && !startsWide(piece)))
            break;
        size += piece.cells.size();
        pieces.push_back(std::move(piece));
    }
    if (size > MaxCells)
        return {};

    // The text, and the cell of each position in it
    QString text;
    std::vector<QPoint> positions;
    qsizetype wanted = -1;
    for (const Piece &piece : pieces) {
        for (int i = 0; i < int(piece.cells.size()); ++i) {
            const QPoint position(piece.first + i, piece.line);
            appendCharacter(text, piece.cells[i]);
            positions.resize(text.size(), position);
            if (position == cell)
                wanted = text.size() - 1;
        }
    }

    for (qsizetype start = 0; start <= wanted;) {
        const qsizetype schemeSize = schemeAt(text, start);
        if (schemeSize == 0) {
            ++start;
            continue;
        }
        const qsizetype end = addressEnd(text, start, schemeSize);
        if (wanted < end) {
            const QString address = text.sliced(start, end - start);
            if (!isComplete(address))
                return {};
            QPoint last = positions[end - 1];
            const auto piece = std::find_if(pieces.cbegin(), pieces.cend(), [&](const Piece &p) {
                return p.line == last.y();
            });
            const int behind = last.x() + 1 - piece->first;
            if (behind < int(piece->cells.size()) && isSecondHalf(piece->cells[behind]))
                last.rx()++;
            return {address, positions[start], last};
        }
        start = end;
    }
    return {};
}

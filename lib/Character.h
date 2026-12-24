/*
    This file is part of Konsole, KDE's terminal.

    SPDX-FileCopyrightText: 2007-2008 Robert Knight <robertknight@gmail.com>
    SPDX-FileCopyrightText: 1997, 1998 Lars Doelle <lars.doelle@on-line.de>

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

#ifndef CHARACTER_H
#define CHARACTER_H

// Qt
#include <QHash>
#include <span>

// Local
#include "CharacterColor.h"

// std
#include <bitset>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace Konsole
{

typedef unsigned char LineProperty;

constexpr auto LINE_DEFAULT = 0;
constexpr auto LINE_WRAPPED = (1 << 0);
constexpr auto LINE_DOUBLEWIDTH = (1 << 1);
constexpr auto LINE_DOUBLEHEIGHT = (1 << 2);

constexpr auto DEFAULT_RENDITION = 0;
constexpr auto RE_BOLD = (1 << 0);
constexpr auto RE_BLINK = (1 << 1);
constexpr auto RE_UNDERLINE = (1 << 2);
constexpr auto RE_REVERSE = (1 << 3); // Screen only
constexpr auto RE_INTENSIVE = (1 << 3); // Widget only
constexpr auto RE_ITALIC = (1 << 4);
constexpr auto RE_CURSOR = (1 << 5);
constexpr auto RE_EXTENDED_CHAR = (1 << 6);
constexpr auto RE_FAINT = (1 << 7);
constexpr auto RE_STRIKEOUT = (1 << 8);
constexpr auto RE_CONCEAL = (1 << 9);
constexpr auto RE_OVERLINE = (1 << 10);

/**
 * A single character in the terminal which consists of a unicode character
 * value, foreground and background colors and a set of rendition attributes
 * which specify how it should be drawn.
 */
class Character
{
public:
    /**
     * Constructs a new character.
     *
     * @param _c The unicode character value of this character.
     * @param _f The foreground color used to draw the character.
     * @param _b The color used to draw the character's background.
     * @param _r A set of rendition flags which specify how this character is to be drawn.
     */
    constexpr inline Character(quint16 _c = ' ',
                               CharacterColor _f = CharacterColor(COLOR_SPACE_DEFAULT, DEFAULT_FORE_COLOR),
                               CharacterColor _b = CharacterColor(COLOR_SPACE_DEFAULT, DEFAULT_BACK_COLOR),
                               quint16 _r = DEFAULT_RENDITION)
        : character(_c)
        , rendition(_r)
        , foregroundColor(_f)
        , backgroundColor(_b)
    {
    }

    union {
        /** The unicode character value for this character. */
        QChar character;
        /**
         * Experimental addition which allows a single Character instance to contain more than
         * one unicode character.
         *
         * (patched) charSequence is the key of the character sequence in the
         * ExtendedCharTable, if the rendition has the flag RE_EXTENDED_CHAR.
         */
        quint16 charSequence;
    };

    /**
     * A combination of RENDITION flags which specify options for drawing the character.
     * (patched) 16 bits: strikeout, conceal and overline do not fit into 8.
     */
    quint16 rendition;

    /** The foreground color used to draw this character. */
    CharacterColor foregroundColor;
    /** The color used to draw this character's background. */
    CharacterColor backgroundColor;

    /**
     * Returns true if this character has a transparent background when
     * it is drawn with the specified @p palette.
     */
    bool isTransparent(const ColorEntry *palette) const;
    /**
     * Returns true if this character should always be drawn in bold when
     * it is drawn with the specified @p palette, independent of whether
     * or not the character has the RE_BOLD rendition flag.
     */
    ColorEntry::FontWeight fontWeight(const ColorEntry *base) const;

    /**
     * returns true if the format (color, rendition flag) of the compared characters is equal
     */
    bool equalsFormat(const Character &other) const;

    /**
     * Compares two characters and returns true if they have the same unicode character value,
     * rendition and colors.
     */
    friend bool operator==(const Character &a, const Character &b);
    /**
     * Compares two characters and returns true if they have different unicode character values,
     * renditions or colors.
     */
    friend bool operator!=(const Character &a, const Character &b);
};

inline bool operator==(const Character &a, const Character &b)
{
    return a.character == b.character && a.rendition == b.rendition && a.foregroundColor == b.foregroundColor && a.backgroundColor == b.backgroundColor;
}

inline bool operator!=(const Character &a, const Character &b)
{
    return a.character != b.character || a.rendition != b.rendition || a.foregroundColor != b.foregroundColor || a.backgroundColor != b.backgroundColor;
}

inline bool Character::isTransparent(const ColorEntry *base) const
{
    return ((backgroundColor._colorSpace == COLOR_SPACE_DEFAULT) && base[backgroundColor._u + 0 + (backgroundColor._v ? BASE_COLORS : 0)].transparent)
        || ((backgroundColor._colorSpace == COLOR_SPACE_SYSTEM) && base[backgroundColor._u + 2 + (backgroundColor._v ? BASE_COLORS : 0)].transparent);
}

inline bool Character::equalsFormat(const Character &other) const
{
    return backgroundColor == other.backgroundColor && foregroundColor == other.foregroundColor && rendition == other.rendition;
}

inline ColorEntry::FontWeight Character::fontWeight(const ColorEntry *base) const
{
    if (backgroundColor._colorSpace == COLOR_SPACE_DEFAULT)
        return base[backgroundColor._u + 0 + (backgroundColor._v ? BASE_COLORS : 0)].fontWeight;
    else if (backgroundColor._colorSpace == COLOR_SPACE_SYSTEM)
        return base[backgroundColor._u + 2 + (backgroundColor._v ? BASE_COLORS : 0)].fontWeight;
    else
        return ColorEntry::UseCurrentFormat;
}

/**
 * (patched) Returns how many cells of @p line fit into a row of @p columns when
 * the row starts with the cell @p first. A double-width character, whose second
 * cell holds the character 0, is not cut in two.
 */
inline int cellsInRow(std::span<const Character> line, int first, int columns)
{
    const int rest = int(line.size()) - first;
    if (rest <= columns)
        return rest;
    return columns > 1 && line[first + columns].character.isNull() ? columns - 1 : columns;
}

/**
 * (patched) A table of the characters that do not fit into a cell: those above
 * U+FFFF and those with combining characters. The cell holds a key into this
 * table instead, and has the flag RE_EXTENDED_CHAR.
 *
 * A key is as large as a QChar, but is never 0 or a blank, so that code which
 * looks for these in the cells does not have to ask the table.
 *
 * All terminals share the table. When it is full, the entries that no cell
 * holds any more are removed. Whatever keeps cells is therefore a User.
 */
class ExtendedCharTable
{
public:
    static constexpr int FirstKey = 0x3001; // after the last blank, U+3000
    static constexpr int Capacity = 0x10000 - FirstKey;
    /** The longest sequence that should be created, in UTF-16 units. */
    static constexpr int MaxLength = 20;

    class User
    {
    public:
        User();
        virtual ~User();
        /** Passes all its cells to markUsed(). */
        virtual void markExtendedChars(ExtendedCharTable &table) const = 0;

    private:
        Q_DISABLE_COPY(User)
    };

    /**
     * Returns the key of this sequence, which is added if it is new, or 0 if
     * the table is full. The key stays valid while a User holds it in a cell
     * and until the next call.
     */
    ushort createExtendedChar(QStringView text);

    /** Returns the sequence with this key, valid until the next createExtendedChar(). */
    QStringView lookupExtendedChar(ushort key) const;

    /** Only from User::markExtendedChars(). */
    void markUsed(std::span<const Character> cells)
    {
        for (const Character &cell : cells) {
            if (cell.rendition & RE_EXTENDED_CHAR)
                _used.set(cell.charSequence);
        }
    }
    void markUsed(const std::bitset<0x10000> &keys)
    {
        _used |= keys;
    }

    int size() const
    {
        return int(_keys.size());
    }

    /** The global ExtendedCharTable instance. Never destroyed, since the order at exit is not known. */
    static ExtendedCharTable &instance;

private:
    ExtendedCharTable() = default;
    Q_DISABLE_COPY(ExtendedCharTable)

    void removeUnused();

    std::deque<std::u16string> _entries; // by key - FirstKey; does not move its elements
    std::unordered_map<std::u16string_view, ushort> _keys; // of the entries
    std::vector<ushort> _freeKeys;
    std::vector<const User *> _users;
    std::bitset<0x10000> _used;
    int _untilNextRemoval = 0;
};

/**
 * (patched) Appends the text of a cell, which is empty for the second cell of a
 * double-width character.
 */
inline void appendCharacter(QString &text, const Character &cell)
{
    if (cell.rendition & RE_EXTENDED_CHAR)
        text += ExtendedCharTable::instance.lookupExtendedChar(cell.charSequence);
    else if (!cell.character.isNull())
        text += cell.character;
}

}
Q_DECLARE_TYPEINFO(Konsole::Character, Q_MOVABLE_TYPE);

#endif // CHARACTER_H

// SPDX-FileCopyrightText: Markus Kuhn
// SPDX-License-Identifier: CC0-1.0

#pragma once

#include <QStringView>

#include <wchar.h>

// (patched) How many cells a character takes, 0 if it combines with the one
// before it, or -1 if it is not shown. The C library is asked, since shells do
// the same.
inline int konsole_wcwidth(char32_t ucs)
{
    if (ucs >= 0x20 && ucs < 0x7f)
        return 1;
    const int width = wcwidth(wchar_t(ucs));
    if (width >= 0)
        return width;

    // The C library does not know it. It may be newer, as many emoji are.
    switch (QChar::category(ucs)) {
    case QChar::Other_Control:
    case QChar::Other_Surrogate:
    case QChar::Separator_Line:
    case QChar::Separator_Paragraph:
        return -1;
    case QChar::Mark_NonSpacing:
    case QChar::Mark_Enclosing:
    case QChar::Other_Format:
        return 0;
    default:
        if (QChar::isNonCharacter(ucs))
            return -1;
        return ucs >= 0x1f300 && ucs <= 0x1faff ? 2 : 1;
    }
}

// single byte char: +1, multi byte char: +2
inline int string_width(QStringView str)
{
    int w = 0;
    for (auto c : str) {
        w += konsole_wcwidth(c.unicode());
    }
    return w;
}

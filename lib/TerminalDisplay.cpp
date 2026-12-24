/*
    This file is part of Konsole, a terminal emulator for KDE.

    SPDX-FileCopyrightText: 2006-2008 Robert Knight <robertknight@gmail.com>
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

// Own
#include "TerminalDisplay.h"

// C++
#include <algorithm>
#include <cmath>
#include <functional>

// Qt
#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QDrag>
#include <QEvent>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QtDebug>

// Konsole
#include "Filter.h"
#include "Screen.h"
#include "ScreenWindow.h"
#include "konsole_wcwidth.h"

// std
#include <ranges>

inline void initResource()
{
    Q_INIT_RESOURCE(terminal);
}

using namespace Konsole;

// (patched) a zero flash time means "do not blink", as in Qt's own text
// controls; a 0 ms timer would keep the event loop busy.
static void startBlinkTimer(QTimer *timer)
{
    if (const int half = QApplication::cursorFlashTime() / 2; half > 0)
        timer->start(half);
}

constexpr auto REPCHAR =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefgjijklmnopqrstuvwxyz"
    "0123456789./+@";

// scroll increment used when dragging selection at top/bottom of window.


// we use this to force QPainter to display text in LTR mode
// more information can be found in: http://unicode.org/reports/tr9/
const QChar LTR_OVERRIDE_CHAR(0x202D);

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Colors                                     */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/* Note that we use ANSI color order (bgr), while IBMPC color order is (rgb)

   Code        0       1       2       3       4       5       6       7
   ----------- ------- ------- ------- ------- ------- ------- ------- -------
   ANSI  (bgr) Black   Red     Green   Yellow  Blue    Magenta Cyan    White
   IBMPC (rgb) Black   Blue    Green   Cyan    Red     Magenta Yellow  White
*/

ScreenWindow *TerminalDisplay::screenWindow() const
{
    return _screenWindow;
}
void TerminalDisplay::setScreenWindow(ScreenWindow *window)
{
    // disconnect existing screen window if any
    if (_screenWindow) {
        disconnect(_screenWindow, nullptr, this, nullptr);
    }

    _screenWindow = window;

    if (window) {
        connect(_screenWindow, &ScreenWindow::outputChanged, this, &TerminalDisplay::updateLineProperties);
        connect(_screenWindow, &ScreenWindow::outputChanged, this, &TerminalDisplay::updateImage);
        connect(_screenWindow, &ScreenWindow::scrollToEnd, this, &TerminalDisplay::scrollToEnd);
        // (patched) output can remove the selection as well
        connect(_screenWindow, &ScreenWindow::outputChanged, this, &TerminalDisplay::selectionChanged);
        connect(_screenWindow, &ScreenWindow::selectionChanged, this, &TerminalDisplay::selectionChanged);
        window->setWindowLines(_lines);
    }
}

std::span<const ColorEntry> TerminalDisplay::colorTable() const
{
    return _colorTable;
}

void TerminalDisplay::setBackgroundColor(const QColor &color)
{
    _colorTable[DEFAULT_BACK_COLOR].color = color;
    QPalette p = palette();
    p.setColor(backgroundRole(), color);
    setPalette(p);

    // Avoid propagating the palette change to the scroll bar
    _scrollBar->setPalette(QApplication::palette());

    update();
}

void TerminalDisplay::setForegroundColor(const QColor &color)
{
    _colorTable[DEFAULT_FORE_COLOR].color = color;

    update();
}

void TerminalDisplay::setColorTable(std::array<ColorEntry, TABLE_COLORS> &&table)
{
    _colorTable = std::move(table);
    setBackgroundColor(_colorTable[DEFAULT_BACK_COLOR].color);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                   Font                                    */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*
   The VT100 has 32 special graphical characters. The usual vt100 extended
   xterm fonts have these at 0x00..0x1f.

   QT's iso mapping leaves 0x00..0x7f without any changes. But the graphicals
   come in here as proper unicode characters.

   We treat non-iso10646 fonts as VT100 extended and do the requiered mapping
   from unicode to 0x00..0x1f. The remaining translation is then left to the
   QCodec.
*/

constexpr bool TerminalDisplay::isLineChar(QChar c) const
{
    // (patched) box drawing and block elements
    return _drawLineChars && c.unicode() >= 0x2500 && c.unicode() <= 0x259F;
}

constexpr bool TerminalDisplay::isLineCharString(QStringView string) const
{
    return (string.size() > 0) && (isLineChar(string[0]));
}

void TerminalDisplay::fontChange(const QFont &)
{
    QFontMetricsF fm(font());
    _fontHeight = fm.height() + _lineSpacing;

    // waba TerminalDisplay 1.123:
    // "Base character width on widest ASCII character. This prevents too wide
    //  characters in the presence of double wide (e.g. Japanese) characters."
    // Get the width from representative normal width characters
    _fontWidth = fm.horizontalAdvance(QLatin1String(REPCHAR)) / (qreal)qstrlen(REPCHAR);

    if (_fontWidth < 1)
        _fontWidth = 1;

    // (patched) measured again with the new font
    for (auto &page : _advances)
        page.clear();

    _fontAscent = fm.ascent();

    Q_EMIT changedFontMetricSignal(_fontHeight, _fontWidth);
    propagateSize();
    update();
}

// void TerminalDisplay::calDrawTextAdditionHeight(QPainter& painter)
//{
//     QRect test_rect, feedback_rect;
//	test_rect.setRect(1, 1, qRound(_fontWidth) * 4, _fontHeight);
//     painter.drawText(test_rect, Qt::AlignBottom, LTR_OVERRIDE_CHAR + QLatin1String("Mq"), &feedback_rect);

//	//qDebug() << "test_rect:" << test_rect << "feeback_rect:" << feedback_rect;

//	_drawTextAdditionHeight = (feedback_rect.height() - _fontHeight) / 2;
//	if(_drawTextAdditionHeight < 0) {
//	  _drawTextAdditionHeight = 0;
//	}

//  _drawTextTestFlag = false;
//}

void TerminalDisplay::setAntialias(bool antialias)
{
    if (_antialiasText != antialias) {
        _antialiasText = antialias;
        setVTFont(m_font);
    }
}

void TerminalDisplay::setVTFont(const QFont &f)
{
    QFont font = f;

    if (!QFontInfo(font).fixedPitch()) {
        qDebug() << "Using a variable-width font in the terminal.  This may cause performance degradation and display/alignment errors.";
    }

    // hint that text should be drawn without anti-aliasing.
    // depending on the user's font configuration, this may not be respected
    // (patched) set both ways, so antialiasing can be switched back on.
    font.setStyleStrategy(_antialiasText ? QFont::PreferDefault : QFont::NoAntialias);

    // experimental optimization.  Konsole assumes that the terminal is using a
    // mono-spaced font, in which case kerning information should have an effect.
    // Disabling kerning saves some computation when rendering text.
    font.setKerning(false);

    m_font = font;
    fontChange(font);
    Q_EMIT vtFontChanged();
}

void TerminalDisplay::setBoldIntense(bool value)
{
    if (_boldIntense != value) {
        _boldIntense = value;
        update(); // (patched) text already on screen keeps its old weight otherwise
        Q_EMIT boldIntenseChanged();
    }
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                         Constructor / Destructor                          */
/*                                                                           */
/* ------------------------------------------------------------------------- */
#include <QDir>

TerminalDisplay::TerminalDisplay(QQuickItem *parent)
    : QQuickPaintedItem(parent)
    , _screenWindow(nullptr)
    , _allowBell(true)
    , _gridLayout(nullptr)
    , _fontHeight(1)
    , _fontWidth(1)
    , _fontAscent(1)
    , _boldIntense(true)
    , _lines(1)
    , _columns(1)
    , _usedLines(1)
    , _usedColumns(1)
    , _contentHeight(1)
    , _contentWidth(1)
    , _randomSeed(0)
    , _resizing(false)
    , _terminalSizeHint(false)
    , _terminalSizeStartup(true)
    , _bidiEnabled(false)
    , _mouseMarks(false)
    , _disabledBracketedPasteMode(false)
    , _actSel(0)
    , _wordSelectionMode(false)
    , _lineSelectionMode(false)
    , _preserveLineBreaks(false)
    , _columnSelectionMode(false)
    , _scrollbarLocation(QTermWidget::NoScrollBar)
    , _wordCharacters(QLatin1String(":@-./_~"))
    , _bellMode(SystemBeepBell)
    , _blinking(false)
    , _hasBlinker(false)
    , _cursorBlinking(false)
    , _hasBlinkingCursor(false)
    , _allowBlinkingText(true)
    , _ctrlDrag(false)
    , _tripleClickMode(SelectWholeLine)
    , _isFixedSize(false)
    , _possibleTripleClick(false)
    , _resizeWidget(nullptr)
    , _resizeTimer(nullptr)
    , _flowControlWarningEnabled(false)
    , _outputSuspendedLabel(nullptr)
    , _lineSpacing(0)
    , _colorsInverted(false)
    , _backgroundOpacity(static_cast<qreal>(1))
    , _filterChain(std::make_unique<TerminalImageFilterChain>())
    , _cursorShape(Emulation::KeyboardCursorShape::BlockCursor)
    , mMotionAfterPasting(NoMoveScreenWindow)
    , _leftBaseMargin(1)
    , _topBaseMargin(1)
    , m_font(QStringLiteral("Monospace"), 12)
    , m_color_role(QPalette::Window)
    , m_full_cursor_height(false)
    , _drawLineChars(true)
{
    initResource();

    // terminal applications are not designed with Right-To-Left in mind,
    // so the layout is forced to Left-To-Right
    // setLayoutDirection(Qt::LeftToRight);

    // The offsets are not yet calculated.
    // Do not calculate these too often to be more smoothly when resizing
    // konsole in opaque mode.
    _topMargin = _topBaseMargin;
    _leftMargin = _leftBaseMargin;

    m_palette = qApp->palette();

    setVTFont(m_font);

    // create scroll bar for scrolling output up and down
    // set the scroll bar's slider to occupy the whole area of the scroll bar initially

    _scrollBar = new QScrollBar();
    setScroll(0, 0);

    _scrollBar->setCursor(Qt::ArrowCursor);
    connect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollBarPositionChanged);
    // qtermwidget: we have to hide it here due the _scrollbarLocation==NoScrollBar
    // check in TerminalDisplay::setScrollBarPosition(ScrollBarPosition position)
    _scrollBar->hide();

    // setup timers for blinking cursor and text
    _blinkTimer = new QTimer(this);
    connect(_blinkTimer, SIGNAL(timeout()), this, SLOT(blinkEvent()));
    _blinkCursorTimer = new QTimer(this);
    connect(_blinkCursorTimer, &QTimer::timeout, this, &TerminalDisplay::blinkCursorEvent);

    //  KCursor::setAutoHideCursor( this, true );

    setUsesMouse(true);
    setBracketedPasteMode(false);
    setColorTable(defaultColorTable());
    // setMouseTracking(true);

    setAcceptedMouseButtons(Qt::LeftButton);

    setFlags(ItemHasContents | ItemAcceptsInputMethod);

    // Setup scrollbar. Be sure it is not darw on screen.
    _scrollBar->setAttribute(Qt::WA_DontShowOnScreen);
    _scrollBar->setVisible(false);
    connect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollbarParamsChanged);

    // TODO Forcing rendering to Framebuffer. We need to determine if this is ok
    // always or if we need to make this customizable.
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    setFillColor(Qt::transparent);

    //  setFocusPolicy( Qt::WheelFocus );

    // enable input method support
    //  setAttribute(Qt::WA_InputMethodEnabled, true);

    // this is an important optimization, it tells Qt
    // that TerminalDisplay will handle repainting its entire area.
    //  setAttribute(Qt::WA_OpaquePaintEvent);

    //  _gridLayout = new QGridLayout(this);
    //  _gridLayout->setContentsMargins(0, 0, 0, 0);

    // (patched) scrolls while a selection is held above or below the text
    _autoScrollTimer = new QTimer(this);
    _autoScrollTimer->setInterval(70);
    connect(_autoScrollTimer, &QTimer::timeout, this, &TerminalDisplay::autoScrollSelection);
}

TerminalDisplay::~TerminalDisplay()
{
    disconnect(_blinkTimer);
    disconnect(_blinkCursorTimer);
    qApp->removeEventFilter(this);

    delete _gridLayout;
    delete _outputSuspendedLabel;
    delete _scrollBar;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                             Display Operations                            */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/**
 A table for emulating the simple (single width) unicode drawing chars.
 It represents the 250x - 257x glyphs. If it's zero, we can't use it.
 if it's not, it's encoded as follows: imagine a 5x5 grid where the points are numbered
 0 to 24 left to top, top to bottom. Each point is represented by the corresponding bit.

 Then, the pixels basically have the following interpretation:
 _|||_
 -...-
 -...-
 -...-
 _|||_

where _ = none
      | = vertical line.
      - = horizontal line.
 */

enum LineEncode {
    TopL = (1 << 1),
    TopC = (1 << 2),
    TopR = (1 << 3),

    LeftT = (1 << 5),
    Int11 = (1 << 6),
    Int12 = (1 << 7),
    Int13 = (1 << 8),
    RightT = (1 << 9),

    LeftC = (1 << 10),
    Int21 = (1 << 11),
    Int22 = (1 << 12),
    Int23 = (1 << 13),
    RightC = (1 << 14),

    LeftB = (1 << 15),
    Int31 = (1 << 16),
    Int32 = (1 << 17),
    Int33 = (1 << 18),
    RightB = (1 << 19),

    BotL = (1 << 21),
    BotC = (1 << 22),
    BotR = (1 << 23)
};

#include "LineFont.h"

// (patched) Lines and blocks are painted as rectangles in device pixels. The
// edges of the cells are rounded only once, so that lines keep their width and
// neighbours touch at every display scale.
struct LineCell {
    QRect rect; // in device pixels
    int unit; // width of a light line
    bool bold;

    int centerX() const
    {
        return rect.x() + rect.width() / 2 - unit / 2;
    }
    int centerY() const
    {
        return rect.y() + rect.height() / 2 - unit / 2;
    }
};

static void drawLineChar(QPainter &paint, const LineCell &cell, uint8_t code)
{
    // The borders of the 5x5 grid: the three inner columns and rows are one
    // light line wide, the outer ones take the rest of the cell.
    const int left = cell.rect.left();
    const int top = cell.rect.top();
    const int right = left + cell.rect.width();
    const int bottom = top + cell.rect.height();
    const int cx = cell.centerX();
    const int cy = cell.centerY();
    const int unit = cell.unit;
    const int xs[] = {left, cx - unit, cx, cx + unit, cx + 2 * unit, right};
    const int ys[] = {top, cy - unit, cy, cy + unit, cy + 2 * unit, bottom};
    const int grow = cell.bold ? unit : 0;
    const QColor color = paint.pen().color();

    const auto points = [toDraw = LineChars[code]](int row) {
        return (toDraw >> (5 * row)) & 0x1f;
    };
    for (int row = 0; row < 5; row++) {
        const int firstRow = row;
        while (row < 4 && points(row + 1) == points(firstRow))
            row++;
        for (int column = 0; column < 5; column++) {
            if (!(points(firstRow) & (1 << column)))
                continue;
            const int firstColumn = column;
            while (column < 4 && points(firstRow) & (1 << (column + 1)))
                column++;
            const QRect line(QPoint(xs[firstColumn], ys[firstRow]), QPoint(xs[column + 1] - 1, ys[row + 1] - 1));
            paint.fillRect(line.adjusted(-grow, -grow, grow, grow) & cell.rect, color);
        }
    }
}

static void drawDashes(QPainter &paint, const LineCell &cell, int count, bool heavy, bool vertical)
{
    const int extra = (heavy ? cell.unit : 0) + (cell.bold ? cell.unit : 0);
    const int across = (vertical ? cell.centerX() : cell.centerY()) - extra;
    const int thickness = cell.unit + 2 * extra;
    const int start = vertical ? cell.rect.top() : cell.rect.left();
    const int length = vertical ? cell.rect.height() : cell.rect.width();

    for (int i = 0; i < count; i++) {
        const int from = length * i / count;
        const int part = length * (i + 1) / count - from;
        const int gap = qMax(1, part / 3);
        const int along = start + from + gap / 2;
        const int dash = qMax(1, part - gap);
        const QRect line = vertical ? QRect(across, along, thickness, dash) : QRect(along, across, dash, thickness);
        paint.fillRect(line & cell.rect, paint.pen().color());
    }
}

static void drawOtherChar(QPainter &paint, const LineCell &cell, uchar code)
{
    // Dashes: light and heavy, horizontal and vertical
    if (0x04 <= code && code <= 0x0B) {
        const int index = code - 0x04;
        drawDashes(paint, cell, index < 4 ? 3 : 4, index & 1, index & 2);
        return;
    }
    if (0x4C <= code && code <= 0x4F) {
        const int index = code - 0x4C;
        drawDashes(paint, cell, 2, index & 1, index & 2);
        return;
    }

    paint.save();
    paint.setClipRect(cell.rect, Qt::IntersectClip);
    paint.setRenderHint(QPainter::Antialiasing);
    paint.setPen(QPen(paint.pen().color(), cell.unit * (cell.bold ? 3 : 1), Qt::SolidLine, Qt::FlatCap));

    const QRectF rect(cell.rect);
    // Rounded corner characters
    if (0x6D <= code && code <= 0x70) {
        // the middle of the lines, from which the corner goes to one side and up or down
        const QPointF center(cell.centerX() + cell.unit / 2.0, cell.centerY() + cell.unit / 2.0);
        const bool toRight = code == 0x6D || code == 0x70;
        const bool down = code == 0x6D || code == 0x6E;
        const qreal r = rect.width() * 3 / 8;
        const QPointF h(toRight ? r : -r, 0);
        const QPointF v(0, down ? r : -r);
        constexpr qreal handle = 0.4477; // makes the curve a quarter of a circle
        QPainterPath path(QPointF(center.x(), down ? rect.bottom() : rect.top()));
        path.lineTo(center + v);
        path.cubicTo(center + v * handle, center + h * handle, center + h);
        path.lineTo(toRight ? rect.right() : rect.left(), center.y());
        paint.drawPath(path);
    }

    // Diagonals
    if (code == 0x71 || code == 0x73) // from upper right to lower left
        paint.drawLine(rect.topRight(), rect.bottomLeft());
    if (code == 0x72 || code == 0x73) // from upper left to lower right
        paint.drawLine(rect.topLeft(), rect.bottomRight());
    paint.restore();
}

// (patched) U+2580 to U+259F
static void drawBlock(QPainter &paint, const LineCell &cell, uchar code)
{
    QColor color = paint.pen().color();
    // fills a part of the cell, given in eighths
    const auto fill = [&](int left, int top, int right, int bottom) {
        const int w = cell.rect.width();
        const int h = cell.rect.height();
        const int x = qMin(qRound(w * left / 8.0), w - 1);
        const int y = qMin(qRound(h * top / 8.0), h - 1);
        paint.fillRect(QRect(cell.rect.x() + x, cell.rect.y() + y, qMax(1, qRound(w * right / 8.0) - x), qMax(1, qRound(h * bottom / 8.0) - y)), color);
    };

    if (code == 0x80) { // upper half
        fill(0, 0, 8, 4);
    } else if (code <= 0x88) { // lower eighths, up to the full block
        fill(0, 0x88 - code, 8, 8);
    } else if (code <= 0x8F) { // left eighths
        fill(0, 0, 0x90 - code, 8);
    } else if (code == 0x90) { // right half
        fill(4, 0, 8, 8);
    } else if (code <= 0x93) { // light, medium and dark shade
        color.setAlphaF(color.alphaF() * (code - 0x90) / 4);
        fill(0, 0, 8, 8);
    } else if (code == 0x94) { // upper eighth
        fill(0, 0, 8, 1);
    } else if (code == 0x95) { // right eighth
        fill(7, 0, 8, 8);
    } else { // quadrants: upper left 1, upper right 2, lower left 4, lower right 8
        constexpr uchar quadrants[] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};
        const uchar parts = quadrants[code - 0x96];
        if (parts & 1)
            fill(0, 0, 4, 4);
        if (parts & 2)
            fill(4, 0, 8, 4);
        if (parts & 4)
            fill(0, 4, 4, 8);
        if (parts & 8)
            fill(4, 4, 8, 8);
    }
}

void TerminalDisplay::drawLineCharString(QPainter &painter, const QRect &rect, int column, QStringView str, const Character *attributes) const
{
    // (patched) paint in device pixels; the caller restores the painter
    const QTransform toDevice = painter.deviceTransform();
    if (toDevice.type() > QTransform::TxScale)
        return; // not a rotated or sheared view
    painter.setWorldTransform(toDevice.inverted() * painter.worldTransform());

    LineCell cell;
    cell.unit = qMax(1, qRound(qMin(toDevice.m11(), toDevice.m22())));
    cell.bold = (attributes->rendition & RE_BOLD) && _boldIntense;

    const auto isRow = [](uint8_t code) { // the same across its whole width
        return code <= 0x01 || code == 0x50 || (code >= 0x80 && code <= 0x88) || (code >= 0x91 && code <= 0x94);
    };

    for (qsizetype i = 0; i < str.size(); i++) {
        if (!isLineChar(str[i]))
            break; // (patched) a combining character after it
        const uint8_t code = static_cast<uint8_t>(str[i].unicode() & 0xffU);
        const int first = column + i;
        while (isRow(code) && i + 1 < str.size() && str[i + 1] == str[i])
            i++;
        const int last = column + i + 1;
        const QPointF topLeft = toDevice.map(QPointF(rect.x() + columnX(first) - columnX(column), rect.y()));
        const QPointF bottomRight = toDevice.map(QPointF(rect.x() + columnX(last) - columnX(column), rect.y() + rect.height()));
        cell.rect = QRect(QPoint(qRound(topLeft.x()), qRound(topLeft.y())), QPoint(qRound(bottomRight.x()) - 1, qRound(bottomRight.y()) - 1));

        if (code >= 0x80)
            drawBlock(painter, cell, code);
        else if (LineChars[code])
            drawLineChar(painter, cell, code);
        else
            drawOtherChar(painter, cell, code);
    }
}

void TerminalDisplay::setKeyboardCursorShape(Emulation::KeyboardCursorShape shape)
{
    if (_cursorShape == shape) {
        return;
    }

    _cursorShape = shape;
    updateCursor();
}

// (patched) see the header
void TerminalDisplay::setProgramCursor(Emulation::KeyboardCursorShape shape, bool blinking)
{
    if (_programCursor && _programCursor->shape == shape && _programCursor->blinking == blinking)
        return;

    _programCursor = ProgramCursor{shape, blinking};
    updateCursorBlinking();
    updateCursor();
}

void TerminalDisplay::resetProgramCursor()
{
    if (!_programCursor)
        return;

    _programCursor.reset();
    updateCursorBlinking();
    updateCursor();
}

Emulation::KeyboardCursorShape TerminalDisplay::keyboardCursorShape() const
{
    return _cursorShape;
}

void TerminalDisplay::setKeyboardCursorColor(bool useForegroundColor, const QColor &color)
{
    if (useForegroundColor)
        _cursorColor = QColor(); // an invalid color means that
                                 // the foreground color of the
                                 // current character should
                                 // be used

    else
        _cursorColor = color;
}
QColor TerminalDisplay::keyboardCursorColor() const
{
    return _cursorColor;
}

qreal TerminalDisplay::backgroundOpacity() const
{
    return _backgroundOpacity;
}

void TerminalDisplay::setBackgroundOpacity(qreal opacity)
{
    const qreal boundedOpacity = qBound(static_cast<qreal>(0), opacity, static_cast<qreal>(1));
    if (qFuzzyCompare(_backgroundOpacity, boundedOpacity)) {
        return;
    }

    _backgroundOpacity = boundedOpacity;
    update();
    Q_EMIT backgroundOpacityChanged();
}

void TerminalDisplay::drawBackground(QPainter &painter, const QRect &rect, const QColor &backgroundColor, bool useOpacitySetting)
{
    // The whole widget rectangle is filled by the background color from
    // the color scheme set in setColorTable(), while the scrollbar is
    // left to the widget style for a consistent look.
    if (useOpacitySetting) {
        QColor color(backgroundColor);
        color.setAlphaF(color.alphaF() * _backgroundOpacity);

        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect, color);
        painter.restore();
    } else
        painter.fillRect(rect, backgroundColor);
}

void TerminalDisplay::drawCursor(QPainter &painter,
                                 const QRect &rect,
                                 const QColor &foregroundColor,
                                 const QColor & /*backgroundColor*/,
                                 bool &invertCharacterColor)
{
    QRect cursorRect = rect;

    // (patched) glyphs sit below the line spacing (see drawCharacters); the old height spilled 1 px into the next row
    if (!m_full_cursor_height)
        cursorRect.setTop(rect.top() + _lineSpacing);

    if (!_cursorBlinking) {
        if (_cursorColor.isValid())
            painter.setPen(_cursorColor);
        else
            painter.setPen(foregroundColor);

        const auto shape = _programCursor ? _programCursor->shape : _cursorShape; // (patched)
        if (shape == Emulation::KeyboardCursorShape::BlockCursor) {
            // draw the cursor outline, adjusting the area so that
            // it is draw entirely inside 'rect'
            float penWidth = qMax(1, painter.pen().width());

            //
            painter.drawRect(cursorRect.adjusted(+penWidth / 2 + fmod(penWidth, 2),
                                                 +penWidth / 2 + fmod(penWidth, 2),
                                                 -penWidth / 2 - fmod(penWidth, 2),
                                                 -penWidth / 2 - fmod(penWidth, 2)));

            // if ( hasFocus() )
            if (hasActiveFocus()) {
                painter.fillRect(cursorRect, _cursorColor.isValid() ? _cursorColor : foregroundColor);

                if (!_cursorColor.isValid()) {
                    // invert the colour used to draw the text to ensure that the character at
                    // the cursor position is readable
                    invertCharacterColor = true;
                }
            }
        } else if (shape == Emulation::KeyboardCursorShape::UnderlineCursor)
            painter.drawLine(cursorRect.left(), cursorRect.bottom(), cursorRect.right(), cursorRect.bottom());
        else if (shape == Emulation::KeyboardCursorShape::IBeamCursor)
            painter.drawLine(cursorRect.left(), cursorRect.top(), cursorRect.left(), cursorRect.bottom());
    }
}

// (patched) bold raises only a base lighter than Bold: Qt 6 counts
// SemiBold as bold(), which used to leave bold text looking plain.
bool TerminalDisplay::usesBold(int rendition) const
{
    return (rendition & RE_BOLD) && _boldIntense && font().weight() < QFont::Bold;
}

// (patched) the width of a glyph, or of a sequence that makes one glyph. It
// can come from a fallback font, and does not have to be that of a cell.
qreal TerminalDisplay::textAdvance(const QString &text, int rendition) const
{
    QFont styled = font();
    if (usesBold(rendition))
        styled.setBold(true);
    if (rendition & RE_ITALIC)
        styled.setItalic(true);
    return QFontMetricsF(styled).horizontalAdvance(text);
}

// (patched) the same for a single character, measured once per font and style
qreal TerminalDisplay::charAdvance(QChar c, int rendition)
{
    const int style = (usesBold(rendition) ? 1 : 0) + (rendition & RE_ITALIC ? 2 : 0);
    std::vector<float> &page = _advances[style * 256 + c.row()];
    if (page.empty())
        page.assign(256, -1);
    float &advance = page[c.cell()];
    if (advance < 0)
        advance = textAdvance(QString(c), rendition);
    return advance;
}

void TerminalDisplay::drawCharacters(QPainter &painter,
                                     const QRect &rect,
                                     int column,
                                     const QString &text,
                                     const Character *style,
                                     bool invertCharacterColor,
                                     qreal spacing)
{
    // don't draw text which is currently blinking
    if (_blinking && (style->rendition & RE_BLINK))
        return;

    // don't draw concealed characters
    if (style->rendition & RE_CONCEAL)
        return;

    // setup bold and underline
    const bool useBold = usesBold(style->rendition);
    const bool useUnderline = style->rendition & RE_UNDERLINE || font().underline();
    const bool useItalic = style->rendition & RE_ITALIC || font().italic();
    const bool useStrikeOut = style->rendition & RE_STRIKEOUT || font().strikeOut();
    const bool useOverline = font().overline();

    // (patched) blanks need no text layout
    if (!useUnderline && !useStrikeOut && !useOverline && std::all_of(text.cbegin(), text.cend(), [](QChar c) {
            return c == QLatin1Char(' ');
        }))
        return;

    painter.setFont(font());

    QFont font = painter.font();
    if (useBold || font.underline() != useUnderline || font.italic() != useItalic || font.strikeOut() != useStrikeOut
        || font.overline() != useOverline) {
        // (patched) never setBold(false): it resets a Light or Medium base
        // weight to Regular, so italic and underlined text lost the style.
        if (useBold)
            font.setBold(true);
        font.setUnderline(useUnderline);
        font.setItalic(useItalic);
        font.setStrikeOut(useStrikeOut);
        font.setOverline(useOverline);
        painter.setFont(font);
    }

    // setup pen
    const CharacterColor &textColor = (invertCharacterColor ? style->backgroundColor : style->foregroundColor);
    QColor color = textColor.color(_colorTable);
    // (patched) dim text: two thirds of its color, one third of its background.
    // Not under the cursor, where the text has to stand out from the block.
    if ((style->rendition & RE_FAINT) && !invertCharacterColor) {
        const QColor back = style->backgroundColor.color(_colorTable);
        color = QColor((2 * color.red() + back.red()) / 3, (2 * color.green() + back.green()) / 3, (2 * color.blue() + back.blue()) / 3);
    }
    QPen pen = painter.pen();
    if (pen.color() != color) {
        pen.setColor(color);
        painter.setPen(color);
    }

    // draw text
    if (isLineCharString(text)) {
        drawLineCharString(painter, rect, column, text, style);
        return;
    }

    // Force using LTR as the document layout for the terminal area, because
    // there is no use cases for RTL emulator and RTL terminal application.
    //
    // This still allows RTL characters to be rendered in the RTL way.
    painter.setLayoutDirection(Qt::LeftToRight);

    // (patched) text starts at the exact position of its column, not at the
    // rounded edge of the cell, so the glyphs of a line keep their distances
    // wherever the line is split into fragments.
    QPointF origin(rect.x() + column * _fontWidth - columnX(column), rect.y() + _fontAscent + _lineSpacing);

    if (spacing < -tolerance()) {
        // (patched) a single glyph that is too wide for its cell. Its shape is
        // centered in the cell; if that does not fit either, a letter gets
        // narrower and a symbol smaller around the middle of the line.
        const QRectF shape = QFontMetricsF(font).boundingRect(text);
        const qreal fit = shape.width() > rect.width() ? rect.width() / shape.width() : 1;
        const qreal middle = _fontAscent * 3 / 8.0;
        painter.translate(rect.x() + rect.width() / 2.0, origin.y() - middle);
        if (fit < 1)
            painter.scale(fit, text.at(0).isLetterOrNumber() ? 1 : fit);
        origin = QPointF(-shape.center().x(), middle);
    } else if (spacing != 0 && (text.size() > 1 || useUnderline || useStrikeOut || useOverline)) {
        // (patched) glyphs of a fallback font, all narrower than their cells.
        // The lines under and through them are as long as the cells, too.
        font.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
        painter.setFont(font);
    }

    if (_bidiEnabled || spacing != 0) {
        painter.drawText(origin, text);
    } else {
        painter.drawText(origin, LTR_OVERRIDE_CHAR + text);
    }
}

void TerminalDisplay::drawTextFragment(QPainter &painter, const QRect &rect, int column, const QString &text, const Character *style, qreal spacing)
{
    painter.save();

    // setup painter
    const QColor foregroundColor = style->foregroundColor.color(_colorTable);
    const QColor backgroundColor = style->backgroundColor.color(_colorTable);

    // draw background if different from the display's background color
    if (backgroundColor != palette().window().color())
        drawBackground(painter, rect, backgroundColor, false /* do not use transparency */);

    // draw cursor shape if the current character is the cursor
    // this may alter the foreground and background colors
    bool invertCharacterColor = false;
    if (style->rendition & RE_CURSOR)
        drawCursor(painter, rect, foregroundColor, backgroundColor, invertCharacterColor);

    // (patched) the overline of a font lies above the cell, where it underlines
    // the row above, so draw it along the top edge of the cell instead
    const bool isHidden = (style->rendition & RE_CONCEAL) || (_blinking && (style->rendition & RE_BLINK));
    if ((style->rendition & RE_OVERLINE) && !isHidden)
        painter.fillRect(QRectF(rect.x(), rect.y(), rect.width(), qMax(1.0, QFontMetricsF(font()).lineWidth())),
                         invertCharacterColor ? backgroundColor : foregroundColor);

    // draw text
    drawCharacters(painter, rect, column, text, style, invertCharacterColor, spacing);

    painter.restore();
}

void TerminalDisplay::setRandomSeed(uint randomSeed)
{
    _randomSeed = randomSeed;
}
uint TerminalDisplay::randomSeed() const
{
    return _randomSeed;
}

// scrolls the image by 'lines', down if lines > 0 or up otherwise.
//
// the terminal emulation keeps track of the scrolling of the character
// image as it receives input, and when the view is updated, it calls scrollImage()
// with the final scroll amount.  this improves performance because scrolling the
// display is much cheaper than re-rendering all the text for the
// part of the image which has moved up or down.
// Instead only new lines have to be drawn
void TerminalDisplay::scrollImage(int lines, const QRect &screenWindowRegion)
{
    // if the flow control warning is enabled this will interfere with the
    // scrolling optimizations and cause artifacts.  the simple solution here
    // is to just disable the optimization whilst it is visible
    if (_outputSuspendedLabel && _outputSuspendedLabel->isVisible())
        return;

    // constrain the region to the display
    // the bottom of the region is capped to the number of lines in the display's
    // internal image - 2, so that the height of 'region' is strictly less
    // than the height of the internal image.
    QRect region = screenWindowRegion;
    region.setBottom(qMin(region.bottom(), this->_lines - 2));

    // return if there is nothing to do
    if (lines == 0 || _image.empty() || !region.isValid() || (region.top() + abs(lines)) >= region.bottom() || this->_lines <= region.height())
        return;

    // hide terminal size label to prevent it being scrolled
    if (_resizeWidget && _resizeWidget->isVisible())
        _resizeWidget->hide();

    // Note:  With Qt 4.4 the left edge of the scrolled area must be at 0
    // to get the correct (newly exposed) part of the widget repainted.
    //
    // The right edge must be before the left edge of the scroll bar to
    // avoid triggering a repaint of the entire widget, the distance is
    // given by SCROLLBAR_CONTENT_GAP
    //
    // Set the QT_FLUSH_PAINT environment variable to '1' before starting the
    // application to monitor repainting.
    //
    int scrollBarWidth = _scrollBar->isHidden()                                               ? 0
        : _scrollBar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, _scrollBar) ? 0
                                                                                              : _scrollBar->width();
    const int SCROLLBAR_CONTENT_GAP = scrollBarWidth == 0 ? 0 : 1;
    QRect scrollRect;
    if (_scrollbarLocation == QTermWidget::ScrollBarLeft) {
        scrollRect.setLeft(scrollBarWidth + SCROLLBAR_CONTENT_GAP);
        scrollRect.setRight(width());
    } else {
        scrollRect.setLeft(0);
        scrollRect.setRight(width() - scrollBarWidth - SCROLLBAR_CONTENT_GAP);
    }
    void *firstCharPos = &_image[region.top() * this->_columns];
    void *lastCharPos = &_image[(region.top() + abs(lines)) * this->_columns];

    int top = _topMargin + (region.top() * qRound(_fontHeight));
    int linesToMove = region.height() - abs(lines);
    int bytesToMove = linesToMove * this->_columns * sizeof(Character);

    Q_ASSERT(linesToMove > 0);
    Q_ASSERT(bytesToMove > 0);

    // scroll internal image
    if (lines > 0) {
        // check that the memory areas that we are going to move are valid
        Q_ASSERT((char *)lastCharPos + bytesToMove < (char *)(_image.data() + (this->_lines * this->_columns)));

        Q_ASSERT((lines * this->_columns) < _imageSize);

        // scroll internal image down
        memmove(firstCharPos, lastCharPos, bytesToMove);

        // set region of display to scroll
        scrollRect.setTop(top);
    } else {
        // check that the memory areas that we are going to move are valid
        Q_ASSERT((char *)firstCharPos + bytesToMove < (char *)(_image.data() + (this->_lines * this->_columns)));

        // scroll internal image up
        memmove(lastCharPos, firstCharPos, bytesToMove);

        // set region of the display to scroll
        scrollRect.setTop(top + abs(lines) * qRound(_fontHeight));
    }
    scrollRect.setHeight(linesToMove * qRound(_fontHeight));

    Q_ASSERT(scrollRect.isValid() && !scrollRect.isEmpty());

    // scroll the display vertically to match internal _image
    // scroll( 0 , qRound(_fontHeight) * (-lines) , scrollRect );
}

QRegion TerminalDisplay::hotSpotRegion() const
{
    QRegion region;
    const auto hotSpots = _filterChain->hotSpots();
    for (Filter::HotSpot *const hotSpot : hotSpots) {
        QRect r;
        if (hotSpot->startLine() == hotSpot->endLine()) {
            r.setLeft(hotSpot->startColumn());
            r.setTop(hotSpot->startLine());
            r.setRight(hotSpot->endColumn());
            r.setBottom(hotSpot->endLine());
            region |= imageToWidget(r);
            ;
        } else {
            r.setLeft(hotSpot->startColumn());
            r.setTop(hotSpot->startLine());
            r.setRight(_columns);
            r.setBottom(hotSpot->startLine());
            region |= imageToWidget(r);
            ;
            for (int line = hotSpot->startLine() + 1; line < hotSpot->endLine(); line++) {
                r.setLeft(0);
                r.setTop(line);
                r.setRight(_columns);
                r.setBottom(line);
                region |= imageToWidget(r);
                ;
            }
            r.setLeft(0);
            r.setTop(hotSpot->endLine());
            r.setRight(hotSpot->endColumn());
            r.setBottom(hotSpot->endLine());
            region |= imageToWidget(r);
            ;
        }
    }
    return region;
}

void TerminalDisplay::processFilters()
{
    if (!_screenWindow)
        return;

    QRegion preUpdateHotSpots = hotSpotRegion();

    // use _screenWindow->getImage() here rather than _image because
    // other classes may call processFilters() when this display's
    // ScreenWindow emits a scrolled() signal - which will happen before
    // updateImage() is called on the display and therefore _image is
    // out of date at this point
    _filterChain->setImage(_screenWindow->getImage(), _screenWindow->windowLines(), _screenWindow->windowColumns(), _screenWindow->getLineProperties());
    _filterChain->process();

    QRegion postUpdateHotSpots = hotSpotRegion();

    update(preUpdateHotSpots | postUpdateHotSpots);
}

void TerminalDisplay::updateImage()
{
    if (!_screenWindow)
        return;

    // TODO QMLTermWidget at the moment I'm disabling this.
    // Since this can't be scrolled we need to determine if this
    // is useful or not.

    // optimization - scroll the existing image where possible and
    // avoid expensive text drawing for parts of the image that
    // can simply be moved up or down
    //  scrollImage( _screenWindow->scrollCount() ,
    //               _screenWindow->scrollRegion() );
    //  _screenWindow->resetScrollCount();

    if (_image.empty()) {
        // Create _image.
        // The emitted changedContentSizeSignal also leads to getImage being recreated, so do this first.
        updateImageSize();
    }

    auto newimg = _screenWindow->getImage();
    int lines = _screenWindow->windowLines();
    int columns = _screenWindow->windowColumns();

    setScroll(_screenWindow->currentLine(), _screenWindow->lineCount());
    updateLineProperties(); // (patched) scrolling comes here without new output

    Q_ASSERT(this->_usedLines <= this->_lines);
    Q_ASSERT(this->_usedColumns <= this->_columns);

    int y, x, len;

    QPoint tL = contentsRect().topLeft();
    int tLx = tL.x();
    int tLy = tL.y();
    _hasBlinker = false;

    CharacterColor cf; // undefined
    CharacterColor _clipboard; // undefined
    int cr = -1; // undefined

    const int linesToUpdate = qMin(this->_lines, qMax(0, lines));
    const int columnsToUpdate = qMin(this->_columns, qMax(0, columns));

    std::vector<QChar> disstrU(columnsToUpdate);
    std::vector<char> dirtyMask(columnsToUpdate + 2);
    QRegion dirtyRegion;

    // debugging variable, this records the number of lines that are found to
    // be 'dirty' ( ie. have changed from the old _image to the new _image ) and
    // which therefore need to be repainted
    int dirtyLineCount = 0;

    for (y = 0; y < linesToUpdate; ++y) {
        const Character *currentLine = &_image[y * _columns];
        const Character *const newLine = &newimg[y * columns];

        bool updateLine = false;

        // The dirty mask indicates which characters need repainting. We also
        // mark surrounding neighbours dirty, in case the character exceeds
        // its cell boundaries
        memset(dirtyMask.data(), 0, columnsToUpdate + 2);

        for (x = 0; x < columnsToUpdate; ++x) {
            if (newLine[x] != currentLine[x]) {
                dirtyMask[x] = true;
            }
        }

        if (!_resizing) // not while _resizing, we're expecting a paintEvent
            for (x = 0; x < columnsToUpdate; ++x) {
                _hasBlinker |= (newLine[x].rendition & RE_BLINK);

                // Start drawing if this character or the next one differs.
                // We also take the next one into account to handle the situation
                // where characters exceed their cell width.
                if (dirtyMask[x]) {
                    QChar c = newLine[x + 0].character;
                    if (!c.unicode())
                        continue;
                    int p = 0;
                    disstrU[p++] = c; // fontMap(c);
                    bool lineDraw = isLineChar(c);
                    bool doubleWidth = (x + 1 == columnsToUpdate) ? false : (newLine[x + 1].character.unicode() == 0);
                    cr = newLine[x].rendition;
                    _clipboard = newLine[x].backgroundColor;
                    if (newLine[x].foregroundColor != cf)
                        cf = newLine[x].foregroundColor;
                    int lln = columnsToUpdate - x;
                    for (len = 1; len < lln; ++len) {
                        const Character &ch = newLine[x + len];

                        if (!ch.character.unicode())
                            continue; // Skip trailing part of multi-col chars.

                        bool nextIsDoubleWidth = (x + len + 1 == columnsToUpdate) ? false : (newLine[x + len + 1].character.unicode() == 0);

                        if (ch.foregroundColor != cf || ch.backgroundColor != _clipboard || ch.rendition != cr || !dirtyMask[x + len]
                            || isLineChar(c) != lineDraw || nextIsDoubleWidth != doubleWidth)
                            break;

                        disstrU[p++] = c; // fontMap(c);
                    }

                    updateLine = true;

                    x += len - 1;
                }
            }

        // both the top and bottom halves of double height _lines must always be redrawn
        // although both top and bottom halves contain the same characters, only
        // the top one is actually
        // drawn.
        if (_lineProperties.size() > y)
            updateLine |= (_lineProperties[y] & LINE_DOUBLEHEIGHT);

        // if the characters on the line are different in the old and the new _image
        // then this line must be repainted.
        if (updateLine) {
            dirtyLineCount++;

            // add the area occupied by this line to the region which needs to be
            // repainted
            // (patched) up to the edges: a slanted glyph can lean out of the last column
            QRect dirtyRect = QRect(tLx, _topMargin + tLy + qRound(_fontHeight) * y, contentsRect().width(), qRound(_fontHeight));

            dirtyRegion |= dirtyRect;
        }

        // replace the line of characters in the old _image with the
        // current line of the new _image
        memcpy((void *)currentLine, (const void *)newLine, columnsToUpdate * sizeof(Character));
    }

    // if the new _image is smaller than the previous _image, then ensure that the area
    // outside the new _image is cleared
    if (linesToUpdate < _usedLines) {
        dirtyRegion |= QRect(tLx,
                             _topMargin + tLy + qRound(_fontHeight) * linesToUpdate,
                             contentsRect().width(),
                             qRound(_fontHeight) * (_usedLines - linesToUpdate));
    }
    _usedLines = linesToUpdate;

    if (columnsToUpdate < _usedColumns) {
        dirtyRegion |= QRect(_leftMargin + tLx + columnX(columnsToUpdate),
                             _topMargin + tLy,
                             contentsRect().width(),
                             qRound(_fontHeight) * this->_lines);
    }
    _usedColumns = columnsToUpdate;

    dirtyRegion |= _inputMethodData.previousPreeditRect;

    // update the parts of the display which have changed
    update(dirtyRegion);
    updateInputMethodCursor();

    if (_hasBlinker && !_blinkTimer->isActive())
        _blinkTimer->start(TEXT_BLINK_DELAY);
    if (!_hasBlinker && _blinkTimer->isActive()) {
        _blinkTimer->stop();
        _blinking = false;
    }
}

void TerminalDisplay::showResizeNotification()
{
}

void TerminalDisplay::setBlinkingCursor(bool blink)
{
    if (_hasBlinkingCursor != blink)
        Q_EMIT blinkingCursorStateChanged();

    _hasBlinkingCursor = blink;
    updateCursorBlinking();
}

// (patched) the user's setting, unless the program asks for a steady cursor
bool TerminalDisplay::cursorBlinks() const
{
    return _hasBlinkingCursor && !(_programCursor && !_programCursor->blinking);
}

void TerminalDisplay::updateCursorBlinking()
{
    const bool blink = cursorBlinks();

    // (patched) only the focused view blinks; focusInEvent starts the timer
    if (blink && hasActiveFocus() && !_blinkCursorTimer->isActive())
        startBlinkTimer(_blinkCursorTimer);

    if (!blink && _blinkCursorTimer->isActive()) {
        _blinkCursorTimer->stop();
        if (_cursorBlinking)
            blinkCursorEvent();
    }
}

void TerminalDisplay::setBlinkingTextEnabled(bool blink)
{
    _allowBlinkingText = blink;

    if (blink && !_blinkTimer->isActive())
        _blinkTimer->start(TEXT_BLINK_DELAY);

    if (!blink && _blinkTimer->isActive()) {
        _blinkTimer->stop();
        _blinking = false;
    }
}

void TerminalDisplay::focusOutEvent(QFocusEvent *)
{
    Q_EMIT termLostFocus();
    clearPreedit(); // (patched)
    // trigger a repaint of the cursor so that it is both visible (in case
    // it was hidden during blinking)
    // and drawn in a focused out state
    _cursorBlinking = false;
    updateCursor();

    _blinkCursorTimer->stop();
    if (_blinking)
        blinkEvent();

    _blinkTimer->stop();
}
void TerminalDisplay::focusInEvent(QFocusEvent *)
{
    Q_EMIT termGetFocus();
    if (cursorBlinks()) {
        // (patched) give the interval: a timer never started has 0 ms and would spin
        startBlinkTimer(_blinkCursorTimer);
    }
    updateCursor();

    if (_hasBlinker)
        _blinkTimer->start();
}

// QMLTermWidget version. See the upstream commented version for reference.
void TerminalDisplay::paint(QPainter *painter)
{
    QRect clipRect = painter->clipBoundingRect().toAlignedRect();
    QRect dirtyRect = clipRect.isValid() ? clipRect : contentsRect();
    drawContents(*painter, dirtyRect);
    drawInputMethodPreeditString(*painter); // (patched)
}

QPoint TerminalDisplay::cursorPosition() const
{
    if (_screenWindow)
        return _screenWindow->cursorPosition();
    else
        return {0, 0};
}

// (patched) the characters being composed, each with the columns it takes
std::vector<std::pair<QString, int>> TerminalDisplay::preeditCharacters() const
{
    std::vector<std::pair<QString, int>> characters;
    const QString &text = _inputMethodData.preeditString;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const bool pair = text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate();
        const int columns = konsole_wcwidth(pair ? QChar::surrogateToUcs4(text.at(i), text.at(i + 1)) : text.at(i).unicode());
        if (columns > 0)
            characters.emplace_back(text.mid(i, pair ? 2 : 1), columns);
        else if (!characters.empty())
            characters.back().first += text.mid(i, pair ? 2 : 1); // a combining character
        if (pair)
            ++i;
    }
    return characters;
}

// (patched) At the cursor, or as far left of it as the text needs to fit into the row.
QRect TerminalDisplay::preeditArea() const
{
    int length = 0;
    for (const auto &[text, columns] : preeditCharacters())
        length += columns;
    const QPoint cursor = cursorPosition();
    return QRect(qMax(0, qMin(cursor.x(), _columns - length)), cursor.y(), length, 1);
}

// (patched) no input method will remove it any more
void TerminalDisplay::clearPreedit()
{
    if (_inputMethodData.preeditString.isEmpty())
        return;
    _inputMethodData.preeditString.clear();
    update(_inputMethodData.previousPreeditRect);
}

QRect TerminalDisplay::preeditRect() const
{
    const QRect area = preeditArea();
    return area.isEmpty() ? QRect() : imageToWidget(area);
}

// (patched) called by paint(); in colors of its own, on the same grid as all text
void TerminalDisplay::drawInputMethodPreeditString(QPainter &painter)
{
    const QRect rect = preeditRect();
    _inputMethodData.previousPreeditRect = rect;
    if (rect.isEmpty())
        return;

    bool invertColors = false;
    const QColor background = _colorTable[DEFAULT_BACK_COLOR].color;
    const QColor foreground = _colorTable[DEFAULT_FORE_COLOR].color;
    const Character style;

    painter.save();
    drawBackground(painter, rect, background, true);
    drawCursor(painter, rect, foreground, background, invertColors);
    painter.restore();

    QPoint position = preeditArea().topLeft();
    for (const auto &[text, columns] : preeditCharacters()) {
        const qreal spacing = columns * _fontWidth - textAdvance(text, style.rendition);
        painter.save();
        drawCharacters(painter,
                       imageToWidget(QRect(position, QSize(columns, 1))),
                       position.x(),
                       text,
                       &style,
                       invertColors,
                       spacing < -tolerance() ? spacing : 0);
        painter.restore();
        position.rx() += columns;
    }
}

FilterChain *TerminalDisplay::filterChain() const
{
    return _filterChain.get();
}

void TerminalDisplay::paintFilters(QPainter &painter)
{
    // get color of character under mouse and use it to draw
    // lines for filters
    QPoint cursorPos = mapFromScene(QCursor::pos()).toPoint();
    int leftMargin = _leftBaseMargin
        + ((_scrollbarLocation == QTermWidget::ScrollBarLeft && !_scrollBar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, _scrollBar))
               ? _scrollBar->width()
               : 0);

    auto charPos = getCharacterPosition(cursorPos);
    Character cursorCharacter = _image[loc(charPos.columns, charPos.lines)];

    painter.setPen(QPen(cursorCharacter.foregroundColor.color(colorTable())));

    // iterate over hotspots identified by the display's currently active filters
    // and draw appropriate visuals to indicate the presence of the hotspot

    const QList<Filter::HotSpot *> spots = _filterChain->hotSpots();
    for (const auto spot : spots) {
        QRegion region;
        if (spot->type() == Filter::HotSpot::Link) {
            QRect r;
            if (spot->startLine() == spot->endLine()) {
                r.setCoords(columnX(spot->startColumn()) + 1 + leftMargin,
                            spot->startLine() * qRound(_fontHeight) + 1 + _topBaseMargin,
                            columnX(spot->endColumn()) - 1 + leftMargin,
                            (spot->endLine() + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
                region |= r;
            } else {
                r.setCoords(columnX(spot->startColumn()) + 1 + leftMargin,
                            spot->startLine() * qRound(_fontHeight) + 1 + _topBaseMargin,
                            columnX(_columns) - 1 + leftMargin,
                            (spot->startLine() + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
                region |= r;
                for (int line = spot->startLine() + 1; line < spot->endLine(); line++) {
                    r.setCoords(columnX(0) + 1 + leftMargin,
                                line * qRound(_fontHeight) + 1 + _topBaseMargin,
                                columnX(_columns) - 1 + leftMargin,
                                (line + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
                    region |= r;
                }
                r.setCoords(columnX(0) + 1 + leftMargin,
                            spot->endLine() * qRound(_fontHeight) + 1 + _topBaseMargin,
                            columnX(spot->endColumn()) - 1 + leftMargin,
                            (spot->endLine() + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
                region |= r;
            }
        }

        for (int line = spot->startLine(); line <= spot->endLine(); line++) {
            int startColumn = 0;
            int endColumn = _columns - 1; // TODO use number of _columns which are actually
                                          // occupied on this line rather than the width of the
                                          // display in _columns

            // ignore whitespace at the end of the lines
            while (QChar(_image[loc(endColumn, line)].character).isSpace() && endColumn > 0)
                endColumn--;

            // increment here because the column which we want to set 'endColumn' to
            // is the first whitespace character at the end of the line
            endColumn++;

            if (line == spot->startLine())
                startColumn = spot->startColumn();
            if (line == spot->endLine())
                endColumn = spot->endColumn();

            // subtract one pixel from
            // the right and bottom so that
            // we do not overdraw adjacent
            // hotspots
            //
            // subtracting one pixel from all sides also prevents an edge case where
            // moving the mouse outside a link could still leave it underlined
            // because the check below for the position of the cursor
            // finds it on the border of the target area
            QRect r;
            r.setCoords(columnX(startColumn) + 1 + leftMargin,
                        line * qRound(_fontHeight) + 1 + _topBaseMargin,
                        columnX(endColumn) - 1 + leftMargin,
                        (line + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
            // Underline link hotspots
            if (spot->type() == Filter::HotSpot::Link) {
                QFontMetricsF metrics(font());

                // find the baseline (which is the invisible line that the characters in the font sit on,
                // with some having tails dangling below)
                qreal baseline = (qreal)r.bottom() - metrics.descent();
                // find the position of the underline below that
                qreal underlinePos = baseline + metrics.underlinePos();

                if (region.contains(mapFromScene(QCursor::pos()).toPoint())) {
                    painter.drawLine(r.left(), underlinePos, r.right(), underlinePos);
                }
            }
            // Marker hotspots simply have a transparent rectanglular shape
            // drawn on top of them
            else if (spot->type() == Filter::HotSpot::Marker) {
                // TODO - Do not use a hardcoded colour for this
                painter.fillRect(r, QBrush(QColor(255, 0, 0, 120)));
            }
        }
    }
}

// (patched) up to this difference a glyph counts as being as wide as its
// cells: positions are in 64ths of a pixel, and what overlaps is not visible.
qreal TerminalDisplay::tolerance() const
{
    return _fontWidth / 16;
}

// (patched) Whether this cell and the next one hold the two letters of a flag.
// The screen keeps them apart, since programs count and erase them one by one.
bool TerminalDisplay::isFlag(int column, int line) const
{
    const Character *const image = &_image[loc(0, line)];
    const auto isLetter = [&](int at) {
        if (at < 0 || at >= _usedColumns || !(image[at].rendition & RE_EXTENDED_CHAR))
            return false;
        const QStringView text = ExtendedCharTable::instance.lookupExtendedChar(image[at].charSequence);
        // U+1F1E6 to U+1F1FF
        return text.size() == 2 && text.at(0) == QChar(0xd83c) && text.at(1) >= QChar(0xdde6) && text.at(1) <= QChar(0xddff);
    };
    if (!isLetter(column) || !isLetter(column + 1))
        return false;
    Character style = image[column];
    style.rendition &= ~RE_CURSOR;
    if (!style.equalsFormat(image[column + 1]))
        return false;
    int before = 0;
    while (isLetter(column - 1 - before))
        before++;
    return before % 2 == 0;
}

// (patched) what is drawn in one cell, or in two for a wide character
TerminalDisplay::Cell TerminalDisplay::cellAt(int column, int line, QString &text)
{
    const Character *const image = &_image[loc(0, line)];
    const Character &character = image[column];

    Cell cell;
    qreal advance = 0;
    if (character.character.unicode() == 0) {
        // the second half of a wide character that lost its first half
        text += QLatin1Char(' ');
        return cell;
    } else if (character.rendition & RE_EXTENDED_CHAR) {
        // sequence of characters
        QString sequence = ExtendedCharTable::instance.lookupExtendedChar(character.charSequence).toString();
        if (isFlag(column, line)) {
            appendCharacter(sequence, image[column + 1]);
            cell.columns = 2;
        }
        text += sequence;
        cell.alone = true;
        advance = textAdvance(sequence, character.rendition);
    } else {
        text += character.character;
        if (isLineChar(character.character)) {
            cell.lineDraw = true;
            return cell;
        }
        advance = charAdvance(character.character, character.rendition);
    }

    if (column + cell.columns < _usedColumns && image[column + cell.columns].character.unicode() == 0)
        cell.columns++;
    cell.spacing = cell.columns * _fontWidth - advance;
    if (qAbs(cell.spacing) < 1 / 100.0)
        cell.spacing = 0;
    const QChar::Direction direction = character.character.direction();
    if (cell.spacing < -tolerance()) {
        cell.alone = true;
    } else if (cell.alone || (cell.spacing != 0 && (direction == QChar::DirR || direction == QChar::DirAL))) {
        cell.alone = true;
        cell.spacing = 0; // there is nothing to space out
    }
    return cell;
}

void TerminalDisplay::drawContents(QPainter &paint, const QRect &rect)
{
    // Draw background
    drawBackground(paint, contentsRect(), _colorTable[DEFAULT_BACK_COLOR].color, true);

    if (_image.empty()) {
        return;
    }

    const int left = contentsRect().left() + _leftMargin;
    const int top = contentsRect().top() + _topMargin;

    // (patched) one column more on both sides, whose glyphs may lean into the area
    const int lux = qBound(0, int((rect.left() - left) / _fontWidth) - 1, _usedColumns - 1);
    const int rlx = qBound(0, int((rect.right() - left) / _fontWidth) + 1, _usedColumns - 1);
    // (patched) rows are laid out every qRound(_fontHeight) pixels, so map back
    // with the same height; the unrounded one picked the next row further down.
    const int rowHeight = qMax(1, qRound(_fontHeight));
    const int luy = qBound(0, (rect.top() - top) / rowHeight, _usedLines - 1);
    const int rly = qBound(0, (rect.bottom() - top) / rowHeight, _usedLines - 1);

    QString text;
    text.reserve(_usedColumns);
    for (int y = luy; y <= rly; y++) {
        // double width and double height lines
        const LineProperty property = y < _lineProperties.size() ? _lineProperties[y] : LineProperty(LINE_DEFAULT);
        const bool scaled = property & (LINE_DOUBLEWIDTH | LINE_DOUBLEHEIGHT);
        QPoint origin(left, top + rowHeight * y);
        int x = lux;
        if (scaled) {
            const int scaleX = property & LINE_DOUBLEWIDTH ? 2 : 1;
            paint.save();
            paint.translate(origin);
            paint.scale(scaleX, property & LINE_DOUBLEHEIGHT ? 2 : 1);
            origin = QPoint(0, 0);
            x /= scaleX;
        }

        if (x > 0 && (!_image[loc(x, y)].character.unicode() || isFlag(x - 1, y)))
            x--; // Search for start of multi-column character

        // (patched) split the line where the colors or the style change, and
        // around glyphs that do not have the width of a cell; every fragment
        // is placed by its column.
        while (x <= rlx) {
            const Character &style = _image[loc(x, y)];
            text.resize(0);
            const Cell first = cellAt(x, y, text);
            int length = first.columns;
            while (!first.alone && x + length <= rlx) {
                const Character &next = _image[loc(x + length, y)];
                if (next.foregroundColor != style.foregroundColor || next.backgroundColor != style.backgroundColor || next.rendition != style.rendition)
                    break;
                const qsizetype size = text.size();
                const Cell cell = cellAt(x + length, y, text);
                if (cell.alone || cell.lineDraw != first.lineDraw || cell.spacing != first.spacing) {
                    text.resize(size);
                    break;
                }
                length += cell.columns;
            }

            const QRect area(origin.x() + columnX(x), origin.y(), columnX(x + length) - columnX(x), rowHeight);
            drawTextFragment(paint, area, x, text, &style, first.spacing);
            x += length;
        }

        if (scaled)
            paint.restore();

        // double-height _lines are represented by two adjacent _lines
        // containing the same characters
        // both _lines will have the LINE_DOUBLEHEIGHT attribute.
        // If the current line has the LINE_DOUBLEHEIGHT attribute,
        // we can therefore skip the next line
        if (property & LINE_DOUBLEHEIGHT)
            y++;
    }
}

void TerminalDisplay::blinkEvent()
{
    if (!_allowBlinkingText)
        return;

    _blinking = !_blinking;

    // TODO:  Optimize to only repaint the areas of the widget
    //  where there is blinking text
    //  rather than repainting the whole widget.
    update();
}

QRect TerminalDisplay::imageToWidget(const QRect &imageArea) const
{
    QRect result;
    result.setLeft(_leftMargin + columnX(imageArea.left()));
    result.setTop(_topMargin + qRound(_fontHeight) * imageArea.top());
    result.setWidth(columnX(imageArea.left() + imageArea.width()) - columnX(imageArea.left()));
    result.setHeight(qRound(_fontHeight) * imageArea.height());

    return result;
}

void TerminalDisplay::updateCursor()
{
    QRect cursorRect = imageToWidget(QRect(cursorPosition(), QSize(1, 1)));
    // (patched) repaint the whole row: glyphs can lean out of their cells
    update(QRect(0, cursorRect.top(), contentsRect().width(), cursorRect.height()));
}

void TerminalDisplay::blinkCursorEvent()
{
    _cursorBlinking = !_cursorBlinking;
    updateCursor();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                  Resizing                                 */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::resizeEvent(QResizeEvent *)
{
    updateImageSize();
    updateImage();
    processFilters();
}

void TerminalDisplay::propagateSize()
{
    if (_isFixedSize) {
        setSize(_columns, _lines);
        return;
    }
    if (!_image.empty())
        updateImageSize();
}

void TerminalDisplay::updateImageSize()
{
    auto oldimg = _image;
    int oldlin = _lines;
    int oldcol = _columns;

    makeImage();

    // copy the old image to reduce flicker
    int lines = qMin(oldlin, _lines);
    int columns = qMin(oldcol, _columns);

    if (!oldimg.empty()) {
        for (int line = 0; line < lines; line++) {
            memcpy((void *)&_image[_columns * line], (void *)&oldimg[oldcol * line], columns * sizeof(Character));
        }
        oldimg.clear();
    }

    if (_screenWindow)
        _screenWindow->setWindowLines(_lines);

    _resizing = (oldlin != _lines) || (oldcol != _columns);

    if (_resizing) {
        showResizeNotification();
        Q_EMIT changedContentSizeSignal(_contentHeight, _contentWidth); // expose resizeEvent
    }

    _resizing = false;
    updateInputMethodCursor(); // (patched) the margin or the font can be another one
}

// showEvent and hideEvent are reimplemented here so that it appears to other classes that the
// display has been resized when the display is hidden or shown.
//
// TODO: Perhaps it would be better to have separate signals for show and hide instead of using
// the same signal as the one for a content size change
void TerminalDisplay::showEvent(QShowEvent *)
{
    Q_EMIT changedContentSizeSignal(_contentHeight, _contentWidth);
}
void TerminalDisplay::hideEvent(QHideEvent *)
{
    Q_EMIT changedContentSizeSignal(_contentHeight, _contentWidth);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Scrollbar                                  */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::scrollBarPositionChanged(int)
{
    if (!_screenWindow)
        return;

    _screenWindow->scrollTo(_scrollBar->value());

    // if the thumb has been moved to the bottom of the _scrollBar then set
    // the display to automatically track new output,
    // that is, scroll down automatically
    // to how new _lines as they are added
    const bool atEndOfOutput = (_scrollBar->value() == _scrollBar->maximum());
    _screenWindow->setTrackOutput(atEndOfOutput);

    updateImage();

    // QMLTermWidget: notify qml side of the change only when needed.
    Q_EMIT scrollbarValueChanged();
}

void TerminalDisplay::setScroll(int cursor, int slines)
{
    // update _scrollBar if the range or value has changed,
    // otherwise return
    //
    // setting the range or value of a _scrollBar will always trigger
    // a repaint, so it should be avoided if it is not necessary
    if (_scrollBar->minimum() == 0 && _scrollBar->maximum() == (slines - _lines) && _scrollBar->value() == cursor) {
        return;
    }

    disconnect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollBarPositionChanged);
    _scrollBar->setRange(0, slines - _lines);
    _scrollBar->setSingleStep(1);
    _scrollBar->setPageStep(_lines);
    _scrollBar->setValue(cursor);
    connect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollBarPositionChanged);
}

void TerminalDisplay::scrollToEnd()
{
    disconnect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollBarPositionChanged);
    _scrollBar->setValue(_scrollBar->maximum());
    connect(_scrollBar, &QAbstractSlider::valueChanged, this, &TerminalDisplay::scrollBarPositionChanged);

    _screenWindow->scrollTo(_scrollBar->value() + 1);
    _screenWindow->setTrackOutput(_screenWindow->atEndOfOutput());
}

void TerminalDisplay::setScrollBarPosition(QTermWidget::ScrollBarPosition position)
{
    if (_scrollbarLocation == position)
        return;

    if (position == QTermWidget::NoScrollBar)
        _scrollBar->hide();
    else
        _scrollBar->show();

    _topMargin = _leftMargin = 1;
    _scrollbarLocation = position;

    propagateSize();
    update();
}

void TerminalDisplay::mousePressEvent(QMouseEvent *ev)
{
    const bool forProgram = isForProgram(ev->modifiers()); // (patched)
    if (ev->button() == Qt::LeftButton)
        _selectedByMouse = false; // (patched)
    if (_possibleTripleClick && (ev->button() == Qt::LeftButton) && !forProgram) {
        mouseTripleClickEvent(ev);
        return;
    }

    if (!contentsRect().contains(ev->pos()))
        return;

    if (!_screenWindow)
        return;

    // (patched) every button alike
    if (forProgram)
        reportMouse(ev->button(), ev->pos(), 0);

    auto [charColumn, charLine] = getCharacterPosition(ev->pos());
    QPoint pos = getCharacterPosition(ev->pos(), true);

    if (ev->button() == Qt::LeftButton) {
        // (patched) Shift extends the last selection, or goes on from the last
        // click. In a program that uses the mouse it starts a selection.
        const bool joinsLines = (ev->modifiers() & Qt::ControlModifier) && !(ev->modifiers() & Qt::AltModifier);
        const bool extends = !programGetsMouse() && (ev->modifiers() & Qt::ShiftModifier) && !joinsLines && _screenWindow->screen()->selectionAnchor();
        if (!extends) {
            _lineSelectionMode = false;
            _wordSelectionMode = false;
        }

        Q_EMIT isBusySelecting(true); // Keep it steady...
        // Drag only when the Control key is hold
        bool selected = false;

        // The receiver of the testIsSelected() signal will adjust
        // 'selected' accordingly.
        // emit testIsSelected(pos.x(), pos.y(), selected);

        selected = _screenWindow->isSelected(charColumn, charLine);

        // (patched) not with Ctrl+Alt, which selects a rectangle, and not when
        // the click is for the program
        const bool drags = selected && !forProgram && (!_ctrlDrag || joinsLines);

        if (drags) {
            // The user clicked inside selected text
            dragInfo.state = diPending;
            dragInfo.start = ev->pos();
        } else {
            // No reason to ever start a drag event
            dragInfo.state = diNone;

            _preserveLineBreaks = !joinsLines;
            _columnSelectionMode = (ev->modifiers() & Qt::AltModifier) && (ev->modifiers() & Qt::ControlModifier);

            if (extends) {
                _actSel = 1;
                _pntSel = QPoint(-1, -1); // the kind of selection can be another one
                extendSelection(ev->pos());
            } else if (!forProgram) {
                _screenWindow->clearSelection();

                // emit clearSelectionSignal();
                pos.ry() += _screenWindow->currentLine();
                _screenWindow->screen()->setSelectionAnchor(Screen::SelectionAnchor{pos, pos}); // (patched)
                _actSel = 1; // left mouse button pressed but nothing selected yet.
            }

            Filter::HotSpot *spot = _filterChain->hotSpotAt(charLine, charColumn);
            if (spot && spot->type() == Filter::HotSpot::Link)
                spot->activate(QLatin1String("click-action"));
        }
    } else if (ev->button() == Qt::MiddleButton) {
        if (!forProgram)
            emitSelection(true, ev->modifiers() & Qt::ControlModifier);
    } else if (ev->button() == Qt::RightButton) {
        if (!forProgram)
            Q_EMIT configureRequest(ev->pos());
    }
}

// (patched) Tells the program about a press (0), a movement (1) or a release (2).
void TerminalDisplay::reportMouse(Qt::MouseButton button, const QPointF &position, int eventType)
{
    CharPos pos = getCharacterPosition(position);
    pos.lines += _scrollBar->value() - _scrollBar->maximum();

    if (eventType == 0) {
        if (pos.lines < 0) // the program does not know the scrollback
            return;
        _reportedButtons |= button;
    }
    pos.lines = qMax(0, pos.lines);

    if (eventType == 1 && pos == _reportedPosition)
        return;
    _reportedPosition = pos;

    const int number = button == Qt::LeftButton ? 0 : button == Qt::MiddleButton ? 1 : 2;
    Q_EMIT mouseSignal(number, pos.columns + 1, pos.lines + 1, eventType);
}

QList<QAction *> TerminalDisplay::filterActions(const QPoint &position)
{
    auto pos = getCharacterPosition(position);

    Filter::HotSpot *spot = _filterChain->hotSpotAt(pos.lines, pos.columns);

    return spot ? spot->actions() : QList<QAction *>();
}

void TerminalDisplay::mouseMoveEvent(QMouseEvent *ev)
{
    int leftMargin = _leftBaseMargin
        + ((_scrollbarLocation == QTermWidget::ScrollBarLeft && !_scrollBar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, _scrollBar))
               ? _scrollBar->width()
               : 0);

    auto charPos = getCharacterPosition(ev->pos());

    // handle filters
    // change link hot-spot appearance on mouse-over
    Filter::HotSpot *spot = _filterChain->hotSpotAt(charPos.lines, charPos.columns);
    if (spot && spot->type() == Filter::HotSpot::Link) {
        QRegion previousHotspotArea = _mouseOverHotspotArea;
        _mouseOverHotspotArea = QRegion();
        QRect r;
        if (spot->startLine() == spot->endLine()) {
            r.setCoords(columnX(spot->startColumn()) + leftMargin,
                        spot->startLine() * qRound(_fontHeight) + _topBaseMargin,
                        columnX(spot->endColumn()) + leftMargin,
                        (spot->endLine() + 1) * qRound(_fontHeight) - 1 + _topBaseMargin);
            _mouseOverHotspotArea |= r;
        } else {
            r.setCoords(columnX(spot->startColumn()) + leftMargin,
                        spot->startLine() * qRound(_fontHeight) + _topBaseMargin,
                        columnX(_columns) - 1 + leftMargin,
                        (spot->startLine() + 1) * qRound(_fontHeight) + _topBaseMargin);
            _mouseOverHotspotArea |= r;
            for (int line = spot->startLine() + 1; line < spot->endLine(); line++) {
                r.setCoords(columnX(0) + leftMargin,
                            line * qRound(_fontHeight) + _topBaseMargin,
                            columnX(_columns) + leftMargin,
                            (line + 1) * qRound(_fontHeight) + _topBaseMargin);
                _mouseOverHotspotArea |= r;
            }
            r.setCoords(columnX(0) + leftMargin,
                        spot->endLine() * qRound(_fontHeight) + _topBaseMargin,
                        columnX(spot->endColumn()) + leftMargin,
                        (spot->endLine() + 1) * qRound(_fontHeight) + _topBaseMargin);
            _mouseOverHotspotArea |= r;
        }
        update(_mouseOverHotspotArea | previousHotspotArea);
    } else if (!_mouseOverHotspotArea.isEmpty()) {
        update(_mouseOverHotspotArea);
        // set hotspot area to an invalid rectangle
        _mouseOverHotspotArea = QRegion();
    }

    // for auto-hiding the cursor, we need mouseTracking
    if (ev->buttons() == Qt::NoButton)
        return;

    // if the terminal is interested in mouse movements
    // then Q_EMIT a mouse movement signal
    // (patched) if it got the press of the button, whatever Shift is now
    if (const Qt::MouseButtons reported = ev->buttons() & _reportedButtons) {
        if (programGetsMouse()) {
            const Qt::MouseButton button = reported & Qt::RightButton ? Qt::RightButton : reported & Qt::MiddleButton ? Qt::MiddleButton : Qt::LeftButton;
            reportMouse(button, ev->position(), 1);
        }
        return;
    }

    if (dragInfo.state == diPending) {
        // we had a mouse down, but haven't confirmed a drag yet
        // if the mouse has moved sufficiently, we will confirm

        //   int distance = KGlobalSettings::dndEventDelay();
        int distance = QApplication::startDragDistance();
        if (ev->position().x() > dragInfo.start.x() + distance || ev->position().x() < dragInfo.start.x() - distance
            || ev->position().y() > dragInfo.start.y() + distance || ev->position().y() < dragInfo.start.y() - distance) {
            // we've left the drag square, we can start a real drag operation now
            Q_EMIT isBusySelecting(false); // Ok.. we can breath again.

            // (patched) the text of this selection, which can be another one
            // than that of the clipboard, and before it is cleared
            const QString text = _screenWindow->selectedText(_preserveLineBreaks);
            _screenWindow->clearSelection();
            doDrag(text);
        }
        return;
    } else if (dragInfo.state == diDragging) {
        // this isn't technically needed because mouseMoveEvent is suppressed during
        // Qt drag operations, replaced by dragMoveEvent
        return;
    }

    if (_actSel == 0)
        return;

    // don't extend selection while pasting
    if (ev->buttons() & Qt::MiddleButton)
        return;

    // (patched) beyond the edge the timer scrolls, however the mouse moves
    _autoScrollPosition = ev->pos();
    if (linesBeyondText(ev->pos().y()) == 0) {
        _autoScrollTimer->stop();
        extendSelection(ev->pos());
    } else if (_autoScrollTimer->isActive()) {
        extendSelection(ev->pos());
    } else {
        _autoScrollTimer->start();
        autoScrollSelection();
    }
}

// (patched) how many lines the position is above (< 0) or below the text
int TerminalDisplay::linesBeyondText(int y) const
{
    const int lineHeight = qRound(_fontHeight);
    const int top = contentsRect().top() + _topMargin;
    const int bottom = top + _usedLines * lineHeight - 1;
    if (y < top)
        return -((top - y) / lineHeight + 1);
    if (y > bottom)
        return (y - bottom) / lineHeight + 1;
    return 0;
}

// (patched)
void TerminalDisplay::autoScrollSelection()
{
    if (_actSel == 0 || !_screenWindow) {
        _autoScrollTimer->stop();
        return;
    }
    _scrollBar->setValue(_scrollBar->value() + linesBeyondText(_autoScrollPosition.y()));
    extendSelection(_autoScrollPosition);
}

// (patched) the mouse is no longer ours, and its release may never arrive
void TerminalDisplay::cancelSelecting()
{
    _autoScrollTimer->stop();
    _actSel = 0;
    _selectedByMouse = false;
    _reportedButtons = Qt::NoButton;
    if (dragInfo.state == diPending)
        dragInfo.state = diNone;
}

void TerminalDisplay::mouseUngrabEvent()
{
    cancelSelecting();
    QQuickPaintedItem::mouseUngrabEvent();
}

void TerminalDisplay::extendSelection(const QPoint &position)
{
    QPoint pos = position;

    if (!_screenWindow)
        return;

    // if ( !contentsRect().contains(ev->pos()) ) return;
    QPoint tL = contentsRect().topLeft();
    int tLx = tL.x();
    int tLy = tL.y();

    // we're in the process of moving the mouse with the left button pressed
    // the mouse cursor will kept caught within the bounds of the text in
    // this widget.

    QRect textBounds(tLx + _leftMargin, tLy + _topMargin, columnX(_usedColumns), _usedLines * qRound(_fontHeight) - 1);

    // Adjust position within text area bounds.
    // (patched) autoScrollSelection() scrolls if it is beyond them
    pos.setX(qBound(textBounds.left(), pos.x(), textBounds.right()));
    pos.setY(qBound(textBounds.top(), pos.y(), textBounds.bottom()));

    // (patched) from here on: the selection is set as a whole each time, from
    // where the mouse was pressed to where it is now. The output can remove
    // the selection, move its text or take it out of the view meanwhile.
    const auto anchor = _screenWindow->screen()->selectionAnchor();
    if (!anchor) {
        _actSel = 0; // resized, or the other screen: this position is no more
        return;
    }
    const QPoint top(0, _screenWindow->currentLine());

    // words and lines extend from the cell under the mouse
    QPoint here = _wordSelectionMode || _lineSelectionMode ? wordPosition(pos) : getCharacterPosition(pos, true);
    if (here + top == _pntSel && anchor->first == _iPntSel && _screenWindow->screen()->hasSelection())
        return; // not moved
    _iPntSel = anchor->first;
    _pntSel = here + top;

    const QPoint anchorFirst = anchor->first - top;
    const QPoint anchorLast = anchor->last - top;
    const auto isBefore = [](const QPoint &a, const QPoint &b) {
        return a.y() < b.y() || (a.y() == b.y() && a.x() < b.x());
    };

    // the first and the last cell to select, in the order they are reached
    QPoint start;
    QPoint end;
    bool empty = false;

    if (_wordSelectionMode) {
        if (isBefore(here, anchorFirst)) {
            // Extend to the start of the word
            int i = loc(here.x(), here.y());
            const QChar selClass = charClassAt(i);
            while (((here.x() > 0) || (here.y() > 0 && (_lineProperties[here.y() - 1] & LINE_WRAPPED))) && charClassAt(i - 1) == selClass) {
                i--;
                if (here.x() > 0)
                    here.rx()--;
                else {
                    here.rx() = _usedColumns - 1;
                    here.ry()--;
                }
            }
            start = anchorLast;
            end = here;
        } else if (isBefore(anchorLast, here)) {
            // Extend to the end of the word
            int i = loc(here.x(), here.y());
            const QChar selClass = charClassAt(i);
            while (((here.x() < _usedColumns - 1) || (here.y() < _usedLines - 1 && (_lineProperties[here.y()] & LINE_WRAPPED)))
                   && charClassAt(i + 1) == selClass) {
                i++;
                if (here.x() < _usedColumns - 1)
                    here.rx()++;
                else {
                    here.rx() = 0;
                    here.ry()++;
                }
            }
            start = anchorFirst;
            end = here;
        } else {
            start = anchorFirst;
            end = anchorLast;
        }
    } else if (_lineSelectionMode) {
        // Extend to complete line
        if (here.y() < anchorFirst.y()) {
            while (here.y() > 0 && (_lineProperties[here.y() - 1] & LINE_WRAPPED))
                here.ry()--;
            start = QPoint(_usedColumns - 1, anchorLast.y());
            end = QPoint(0, here.y());
        } else {
            while (here.y() < _usedLines - 1 && (_lineProperties[here.y()] & LINE_WRAPPED))
                here.ry()++;
            start = QPoint(0, anchorFirst.y());
            end = QPoint(_usedColumns - 1, qMax(here.y(), anchorLast.y()));
        }
    } else if (_columnSelectionMode) {
        // both positions are gaps between two columns
        const bool toTheRight = here.x() > anchorFirst.x();
        start = QPoint(toTheRight ? anchorFirst.x() : anchorFirst.x() - 1, anchorFirst.y());
        end = QPoint(toTheRight ? here.x() - 1 : here.x(), here.y());
        empty = here.x() == anchorFirst.x();
    } else if (isBefore(here, anchorFirst)) {
        start = QPoint(anchorFirst.x() - 1, anchorFirst.y());
        end = here;
        empty = loc(end.x(), end.y()) > loc(start.x(), start.y());
    } else {
        // a start behind the last column is one before the next line
        start = anchorFirst.x() < _usedColumns ? anchorFirst : QPoint(0, anchorFirst.y() + 1);
        end = QPoint(here.x() - 1, here.y());
        empty = loc(end.x(), end.y()) < loc(start.x(), start.y());
    }

    if (empty) {
        if (_screenWindow->screen()->hasSelection())
            _screenWindow->clearSelection();
        return;
    }

    _actSel = 2; // within selection
    _selectedByMouse = true; // (patched)
    _screenWindow->setSelectionStart(start.x(), start.y(), _columnSelectionMode && !_lineSelectionMode && !_wordSelectionMode);
    _screenWindow->setSelectionEnd(end.x(), end.y());
}

void TerminalDisplay::mouseReleaseEvent(QMouseEvent *ev)
{
    if (!_screenWindow)
        return;

    if (ev->button() == Qt::LeftButton) {
        _autoScrollTimer->stop(); // (patched)
        Q_EMIT isBusySelecting(false);
        if (dragInfo.state == diPending) {
            // We had a drag event pending but never confirmed.  Kill selection
            _screenWindow->clearSelection();
            // emit clearSelectionSignal();
        } else {
            // (patched) also after a key press, which resets _actSel
            if (_selectedByMouse && _screenWindow->screen()->hasSelection()) {
                setSelection(_screenWindow->selectedText(_preserveLineBreaks));
            }

            _actSel = 0;
        }
        _selectedByMouse = false; // (patched)
        dragInfo.state = diNone;
    }

    // (patched) the program gets a release only after its press
    if (_reportedButtons & ev->button()) {
        _reportedButtons &= ~Qt::MouseButtons(ev->button());
        if (programGetsMouse())
            reportMouse(ev->button(), ev->pos(), 2);
    }
}

CharPos TerminalDisplay::getCharacterPosition(const QPointF &widgetPoint, bool edge) const
{
    int line, column = 0;

    line = (widgetPoint.y() - contentsRect().top() - _topMargin) / qRound(_fontHeight);
    if (line < 0)
        line = 0;
    if (line >= _usedLines)
        line = _usedLines - 1;

    // (patched) the cell at this position, by the grid the text is drawn on
    const qreal x = qMax(0.0, widgetPoint.x() - contentsRect().left() - _leftMargin);
    column = x / _fontWidth;
    if (x < columnX(column))
        column--;
    else if (x >= columnX(column + 1))
        column++;

    // (patched) only a drag selection asks for the nearest edge between two
    // characters; everything else means the cell under the mouse.
    if (!edge)
        return {qMin(column, _usedColumns - 1), line};
    if (x >= (columnX(column) + columnX(column + 1)) / 2.0)
        column++;

    // the column value returned can be equal to _usedColumns, which
    // is the position just after the last character displayed in a line.
    //
    // this is required so that the user can select characters in the right-most
    // column (or left-most for right-to-left input)
    if (column > _usedColumns)
        column = _usedColumns;

    return {column, line};
}

// (patched) for selecting words: a click on the second half of a wide
// character means that character, which is stored in its first half
CharPos TerminalDisplay::wordPosition(const QPointF &widgetPoint) const
{
    CharPos pos = getCharacterPosition(widgetPoint);
    if (pos.columns > 0 && _image[loc(pos.columns, pos.lines)].character.unicode() == 0)
        pos.columns--;
    return pos;
}

void TerminalDisplay::updateFilters()
{
    if (!_screenWindow)
        return;

    processFilters();
}

void TerminalDisplay::updateLineProperties()
{
    if (!_screenWindow)
        return;

    _lineProperties = _screenWindow->getLineProperties();
}

void TerminalDisplay::mouseDoubleClickEvent(QMouseEvent *ev)
{
    if (ev->button() != Qt::LeftButton)
        return;
    if (!_screenWindow)
        return;

    // pass on double click as two clicks.
    // (patched) Both were already sent by the click handler: Qt Quick delivers
    // the second press as well, before the double click.
    if (isForProgram(ev->modifiers()))
        return;

    _screenWindow->clearSelection();
    QPoint pos = wordPosition(ev->pos());
    QPoint bgnSel = pos;
    QPoint endSel = pos;
    int i = loc(bgnSel.x(), bgnSel.y());

    _wordSelectionMode = true;

    // find word boundaries...
    QChar selClass = charClassAt(i);
    {
        // find the start of the word
        int x = bgnSel.x();
        while (((x > 0) || (bgnSel.y() > 0 && (_lineProperties[bgnSel.y() - 1] & LINE_WRAPPED))) && charClassAt(i - 1) == selClass) {
            i--;
            if (x > 0)
                x--;
            else {
                x = _usedColumns - 1;
                bgnSel.ry()--;
            }
        }

        bgnSel.setX(x);
        _screenWindow->setSelectionStart(bgnSel.x(), bgnSel.y(), false);

        // find the end of the word
        i = loc(endSel.x(), endSel.y());
        x = endSel.x();
        while (((x < _usedColumns - 1) || (endSel.y() < _usedLines - 1 && (_lineProperties[endSel.y()] & LINE_WRAPPED)))
               && charClassAt(i + 1) == selClass) {
            i++;
            if (x < _usedColumns - 1)
                x++;
            else {
                x = 0;
                endSel.ry()++;
            }
        }

        endSel.setX(x);

        // In word selection mode don't select @ (64) if at end of word.
        if ((QChar(_image[i].character) == QLatin1Char('@')) && ((endSel.x() - bgnSel.x()) > 0))
            endSel.setX(x - 1);

        _actSel = 2; // within selection
        _selectedByMouse = true; // (patched)

        _screenWindow->setSelectionEnd(endSel.x(), endSel.y());

        // (patched) the whole word stays selected when the mouse extends it
        const QPoint top(0, _screenWindow->currentLine());
        _screenWindow->screen()->setSelectionAnchor(Screen::SelectionAnchor{bgnSel + top, endSel + top});

        setSelection(_screenWindow->selectedText(_preserveLineBreaks));
    }

    _possibleTripleClick = true;

    QTimer::singleShot(QApplication::doubleClickInterval(), this, SLOT(tripleClickTimeout()));
}

void TerminalDisplay::wheelEvent(QWheelEvent *ev)
{
    if (ev->angleDelta().y() == 0) // orientation is not verical
        return;

    // if the terminal program is not interested mouse events
    // then send the event to the scrollbar if the slider has room to move
    // (patched) or send simulated up / down key presses to a full-screen program
    // for the benefit of programs such as 'less'. At a shell prompt, without
    // scrollback, they would bring back earlier commands.
    if (!programGetsMouse()) {
        bool canScroll = _scrollBar->maximum() > 0;
        if (canScroll)
            _scrollBar->event(ev);
        else if (_usesAlternateScreen && acceptsInput()) {
            // assume that each Up / Down key event will cause the terminal application
            // to scroll by one line.
            //
            // to get a reasonable scrolling speed, scroll by one line for every 5 degrees
            // of mouse wheel rotation.  Mouse wheels typically move in steps of 15 degrees,
            // giving a scroll of 3 lines
            // angleDelta() gives rotation in eighths of a degree
            const int linesToScroll = wheelSteps(ev, 5 * 8);
            const int key = linesToScroll > 0 ? Qt::Key_Up : Qt::Key_Down;

            QKeyEvent keyScrollEvent(QEvent::KeyPress, key, Qt::NoModifier);

            for (int i = 0; i < abs(linesToScroll); i++)
                Q_EMIT keyPressedSignal(&keyScrollEvent, false);
        }
    } else {
        // terminal program wants notification of mouse activity
        // (patched) one for each notch of a wheel
        auto pos = getCharacterPosition(ev->position());
        const int steps = wheelSteps(ev, 120);

        for (int i = 0; i < abs(steps); i++)
            Q_EMIT mouseSignal(steps > 0 ? 4 : 5, pos.columns + 1, pos.lines + 1 + _scrollBar->value() - _scrollBar->maximum(), 0);
    }
}

// (patched) Touchpads and high-resolution wheels report a movement in small
// pieces. Returns how many whole steps of 'angle' they make up, positive for
// up, and keeps the rest for the next event.
int TerminalDisplay::wheelSteps(const QWheelEvent *ev, int angle)
{
    const QPoint delta = ev->angleDelta();
    if (qAbs(delta.y()) < qAbs(delta.x())) // sideways
        return 0;

    if ((delta.y() > 0) != (_wheelDelta > 0))
        _wheelDelta = 0;
    _wheelDelta += delta.y();
    const int steps = _wheelDelta / angle;
    _wheelDelta -= steps * angle;
    return steps;
}

void TerminalDisplay::tripleClickTimeout()
{
    _possibleTripleClick = false;
}

void TerminalDisplay::mouseTripleClickEvent(QMouseEvent *ev)
{
    if (!_screenWindow)
        return;

    QPoint pos = getCharacterPosition(ev->pos());
    QPoint begin; // (patched)

    _screenWindow->clearSelection();

    _lineSelectionMode = true;
    _wordSelectionMode = false;

    _actSel = 2; // within selection
    _selectedByMouse = true; // (patched)
    Q_EMIT isBusySelecting(true); // Keep it steady...

    while (pos.y() > 0 && (_lineProperties[pos.y() - 1] & LINE_WRAPPED))
        pos.ry()--;

    if (_tripleClickMode == SelectForwardsFromCursor) {
        // find word boundary start
        int i = loc(pos.x(), pos.y());
        QChar selClass = charClassAt(i);
        int x = pos.x();

        while (((x > 0) || (pos.y() > 0 && (_lineProperties[pos.y() - 1] & LINE_WRAPPED))) && charClassAt(i - 1) == selClass) {
            i--;
            if (x > 0)
                x--;
            else {
                x = _columns - 1;
                pos.ry()--;
            }
        }

        _screenWindow->setSelectionStart(x, pos.y(), false);
        begin = QPoint(x, pos.y());
    } else if (_tripleClickMode == SelectWholeLine) {
        _screenWindow->setSelectionStart(0, pos.y(), false);
        begin = QPoint(0, pos.y());
    }

    while (pos.y() < _lines - 1 && (_lineProperties[pos.y()] & LINE_WRAPPED))
        pos.ry()++;

    _screenWindow->setSelectionEnd(_columns - 1, pos.y());

    setSelection(_screenWindow->selectedText(_preserveLineBreaks));

    // (patched) all of the line stays selected when the mouse extends it
    const QPoint top(0, _screenWindow->currentLine());
    _screenWindow->screen()->setSelectionAnchor(Screen::SelectionAnchor{begin + top, QPoint(_columns - 1, pos.y()) + top});
}

bool TerminalDisplay::focusNextPrevChild(bool next)
{
    if (next)
        return false; // This disables changing the active part in konqueror
                      // when pressing Tab
    return false;
    // return QWidget::focusNextPrevChild( next );
}

// (patched) the second cell of a double-width character, which holds the
// character 0, belongs to the word its character is in
QChar TerminalDisplay::charClassAt(int index) const
{
    if (index > 0 && _image[index].character.isNull())
        index--;
    const Character &character = _image[index];
    if (!(character.rendition & RE_EXTENDED_CHAR))
        return charClass(character.character);

    // a sequence belongs where its first character does
    const auto text = ExtendedCharTable::instance.lookupExtendedChar(character.charSequence).toUcs4();
    const char32_t first = text.value(0);
    if (first <= 0xffff)
        return charClass(QChar(first));
    // a class that no 16-bit character has, for each symbol its own
    return QChar::isLetterOrNumber(first) ? QLatin1Char('a') : QChar(0xd800 + (first & 0x7ff));
}

QChar TerminalDisplay::charClass(QChar qch) const
{
    if (qch.isSpace())
        return QLatin1Char(' ');

    if (qch.isLetterOrNumber() || _wordCharacters.contains(qch, Qt::CaseInsensitive))
        return QLatin1Char('a');

    return qch;
}

void TerminalDisplay::setWordCharacters(const QString &wc)
{
    _wordCharacters = wc;
}

void TerminalDisplay::setUsesMouse(bool on)
{
    if (_mouseMarks != on) {
        _mouseMarks = on;
        _wheelDelta = 0; // (patched)
        setCursor(programGetsMouse() ? Qt::ArrowCursor : Qt::IBeamCursor);
        Q_EMIT usesMouseChanged();
    }
}

// (patched)
void TerminalDisplay::acceptsInputChanged()
{
    setCursor(programGetsMouse() ? Qt::ArrowCursor : Qt::IBeamCursor);
    updateInputMethod(Qt::ImEnabled);
    if (!acceptsInput())
        clearPreedit();
}

bool TerminalDisplay::usesMouse() const
{
    return _mouseMarks;
}

// (patched)
void TerminalDisplay::setUsesAlternateScreen(bool on)
{
    _usesAlternateScreen = on;
    _wheelDelta = 0;
}

void TerminalDisplay::setBracketedPasteMode(bool on)
{
    _bracketedPasteMode = on;
}
bool TerminalDisplay::bracketedPasteMode() const
{
    return _bracketedPasteMode;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                               Clipboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

#undef KeyPress

// (patched) Copied text can contain hidden control characters. To a program they
// are keys: ESC[201~ ends a bracketed paste, so that the rest runs as a command.
static QString withoutControlCharacters(QString text)
{
    text.removeIf([](QChar c) {
        return c.category() == QChar::Other_Control && c != u'\t' && c != u'\n' && c != u'\r';
    });
    return text;
}

// (patched)
QString TerminalDisplay::quotedUrls(const QList<QUrl> &urls)
{
    // letters and digits of any script, and what has no meaning in any shell
    static const QRegularExpression unsafe(QStringLiteral("[^\\p{L}\\p{N}\\p{M}_@%+=:,./-]"));
    QString result;
    for (const QUrl &url : urls) {
        QString text = url.isLocalFile() ? url.toLocalFile() : url.toString();
        if (text.contains(unsafe))
            text = QLatin1Char('\'') + text.replace(QLatin1Char('\''), QLatin1String("'\\''")) + QLatin1Char('\'');
        result += text + QLatin1Char(' ');
    }
    return result;
}

void TerminalDisplay::emitSelection(bool useXselection, bool appendReturn)
{
    const auto mode = useXselection ? QClipboard::Selection : QClipboard::Clipboard;

    // (patched) files copied in a file manager; it offers no text of its own
    const QMimeData *mimeData = QApplication::clipboard()->mimeData(mode);
    const QList<QUrl> urls = mimeData ? mimeData->urls() : QList<QUrl>();
    if (!urls.isEmpty() && std::all_of(urls.begin(), urls.end(), std::mem_fn(&QUrl::isLocalFile)))
        requestPaste(quotedUrls(urls), appendReturn);
    else
        requestPaste(QApplication::clipboard()->text(mode), appendReturn);
}

// (patched) the question is asked by whoever receives the signal
void TerminalDisplay::requestPaste(const QString &pasted, bool appendReturn)
{
    if (_confirmMultilinePaste && !bracketsPaste()) {
        const QString text = withoutControlCharacters(pasted);
        if (text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'))) {
            Q_EMIT multilinePasteRequested(text);
            return;
        }
    }
    sendPaste(pasted, appendReturn);
}

// (patched) for any text, not only that of the clipboard
void TerminalDisplay::sendPaste(const QString &pasted, bool appendReturn)
{
    if (!_screenWindow)
        return;

    // Paste Clipboard by simulating keypress events
    QString text = withoutControlCharacters(pasted);
    if (!text.isEmpty()) {
        text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        text.replace(QLatin1Char('\n'), QLatin1Char('\r'));

        if (_trimPastedTrailingNewlines) {
            text.replace(QRegularExpression(QStringLiteral("\\r+$")), QString());
        }

        bracketText(text);

        // appendReturn is intentionally handled _after_ enclosing texts with brackets as
        // that feature is used to allow execution of commands immediately after paste.
        // Ref: https://bugs.kde.org/show_bug.cgi?id=16179
        // Ref: https://github.com/KDE/konsole/commit/83d365f2ebfe2e659c1e857a2f5f247c556ab571
        if (appendReturn) {
            text.append(QLatin1Char('\r'));
        }

        QKeyEvent e(QEvent::KeyPress, 0, Qt::NoModifier, text);
        Q_EMIT keyPressedSignal(&e, true); // expose as a big fat keypress event

        _screenWindow->clearSelection();

        switch (mMotionAfterPasting) {
        case MoveStartScreenWindow:
            // Temporarily stop tracking output, or pasting contents triggers
            // ScreenWindow::notifyOutputChanged() and the latter scrolls the
            // terminal to the last line. It will be re-enabled when needed
            // (e.g., scrolling to the last line).
            _screenWindow->setTrackOutput(false);
            _screenWindow->scrollTo(0);
            break;
        case MoveEndScreenWindow:
            scrollToEnd();
            break;
        case NoMoveScreenWindow:
            break;
        }
    }
}

void TerminalDisplay::bracketText(QString &text) const
{
    if (bracketsPaste()) {
        text.prepend(QLatin1String("\033[200~"));
        text.append(QLatin1String("\033[201~"));
    }
}

void TerminalDisplay::setSelection(const QString &t)
{
    // (patched) blanks would only replace what was copied before
    if (t.trimmed().isEmpty())
        return;

    Q_EMIT textSelected(t);
    if (QApplication::clipboard()->supportsSelection()) {
        QApplication::clipboard()->setText(t, QClipboard::Selection);
    }
}

void TerminalDisplay::copyClipboard()
{
    if (!_screenWindow)
        return;

    QString text = _screenWindow->selectedText(_preserveLineBreaks);
    if (!text.isEmpty())
        QApplication::clipboard()->setText(text);
}

void TerminalDisplay::pasteClipboard()
{
    emitSelection(false, false);
}

void TerminalDisplay::pasteSelection()
{
    emitSelection(true, false);
}

void TerminalDisplay::setConfirmMultilinePaste(bool confirmMultilinePaste)
{
    _confirmMultilinePaste = confirmMultilinePaste;
}

void TerminalDisplay::setTrimPastedTrailingNewlines(bool trimPastedTrailingNewlines)
{
    _trimPastedTrailingNewlines = trimPastedTrailingNewlines;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Keyboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::setFlowControlWarningEnabled(bool enable)
{
    _flowControlWarningEnabled = enable;

    // if the dialog is currently visible and the flow control warning has
    // been disabled then hide the dialog
    if (!enable)
        outputSuspended(false);
}

void TerminalDisplay::setMotionAfterPasting(MotionAfterPasting action)
{
    mMotionAfterPasting = action;
}

int TerminalDisplay::motionAfterPasting()
{
    return mMotionAfterPasting;
}

void TerminalDisplay::keyPressEvent(QKeyEvent *event)
{
    _actSel = 0; // Key stroke implies a screen update, so TerminalDisplay won't
                 // know where the current selection is.

    if (cursorBlinks()) {
        startBlinkTimer(_blinkCursorTimer);
        if (_cursorBlinking)
            blinkCursorEvent();
        else
            _cursorBlinking = false;
    }

    Q_EMIT keyPressedSignal(event, false);

    event->accept();
}

void TerminalDisplay::inputMethodEvent(QInputMethodEvent *event)
{
    QKeyEvent keyEvent(QEvent::KeyPress, 0, Qt::NoModifier, event->commitString());
    Q_EMIT keyPressedSignal(&keyEvent, false);

    _inputMethodData.preeditString = event->preeditString();
    // (patched) as typing does; the text stands at the cursor
    if (!_inputMethodData.preeditString.isEmpty() && _screenWindow && !_screenWindow->atEndOfOutput())
        scrollToEnd();
    update(preeditRect() | _inputMethodData.previousPreeditRect);

    event->accept();
}

// (patched) QQuickItem::event() asks this for each thing an input method wants
// to know. The text around the cursor is not offered: some input methods would
// try to change it, which only the program in the terminal can do.
QVariant TerminalDisplay::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return acceptsInput();
    case Qt::ImHints:
        return QVariant(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    case Qt::ImCursorRectangle:
    case Qt::ImAnchorRectangle:
        return QRectF(imageToWidget(QRect(cursorPosition(), QSize(1, 1))));
    case Qt::ImFont:
        return font();
    default:
        return QQuickPaintedItem::inputMethodQuery(query);
    }
}

// (patched) The candidates of an input method are shown next to the cursor.
void TerminalDisplay::updateInputMethodCursor()
{
    const QRect cursor = imageToWidget(QRect(cursorPosition(), QSize(1, 1)));
    if (cursor != _inputMethodData.cursor) {
        _inputMethodData.cursor = cursor;
        updateInputMethod(Qt::ImCursorRectangle);
        if (!_inputMethodData.preeditString.isEmpty())
            update(preeditRect());
    }
}

bool TerminalDisplay::handleShortcutOverrideEvent(QKeyEvent *keyEvent)
{
    int modifiers = keyEvent->modifiers();

    //  When a possible shortcut combination is pressed,
    //  Q_EMIT the overrideShortcutCheck() signal to allow the host
    //  to decide whether the terminal should override it or not.
    if (modifiers != Qt::NoModifier) {
        int modifierCount = 0;
        unsigned int currentModifier = Qt::ShiftModifier;

        while (currentModifier <= Qt::KeypadModifier) {
            if (modifiers & currentModifier)
                modifierCount++;
            currentModifier <<= 1;
        }
        if (modifierCount < 2) {
            bool override = false;
            Q_EMIT overrideShortcutCheck(keyEvent, override);
            if (override) {
                keyEvent->accept();
                return true;
            }
        }
    }

    // Override any of the following shortcuts because
    // they are needed by the terminal
    int keyCode = keyEvent->key() | modifiers;
    switch (keyCode) {
    // list is taken from the QLineEdit::event() code
    case Qt::Key_Tab:
    case Qt::Key_Delete:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_Backspace:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Escape:
        keyEvent->accept();
        return true;
    }
    return false;
}

bool TerminalDisplay::event(QEvent *event)
{
    bool eventHandled = false;
    switch (event->type()) {
    case QEvent::ShortcutOverride:
        eventHandled = handleShortcutOverrideEvent((QKeyEvent *)event);
        break;
    case QEvent::PaletteChange:
    case QEvent::ApplicationPaletteChange:
        _scrollBar->setPalette(QApplication::palette());
        break;
    default:
        break;
    }
    return eventHandled ? true : QQuickItem::event(event);
}

void TerminalDisplay::setBellMode(int mode)
{
    _bellMode = mode;
}

void TerminalDisplay::enableBell()
{
    _allowBell = true;
}

void TerminalDisplay::bell(const QString &message)
{
    if (_bellMode == NoBell)
        return;

    // limit the rate at which bells can occur
    //...mainly for sound effects where rapid bells in sequence
    // produce a horrible noise
    if (_allowBell) {
        _allowBell = false;
        QTimer::singleShot(500, this, SLOT(enableBell()));

        if (_bellMode == SystemBeepBell) {
            QApplication::beep();
        } else if (_bellMode == NotifyBell) {
            Q_EMIT notifyBell(message);
        } else if (_bellMode == VisualBell) {
            swapColorTable();
            QTimer::singleShot(200, this, SLOT(swapColorTable()));
        }
    }
}

void TerminalDisplay::selectionChanged()
{
    // (patched) only when it changes, and without building the text
    const bool available = _screenWindow && _screenWindow->screen()->hasSelection();
    if (available != _copyAvailable) {
        _copyAvailable = available;
        Q_EMIT copyAvailable(available);
    }
}

void TerminalDisplay::swapColorTable()
{
    ColorEntry color = _colorTable[1];
    _colorTable[1] = _colorTable[0];
    _colorTable[0] = color;
    _colorsInverted = !_colorsInverted;
    update();
}

void TerminalDisplay::clearImage()
{
    // We initialize _image[_imageSize] too. See makeImage()
    for (int i = 0; i <= _imageSize; i++) {
        _image[i].character = u' ';
        _image[i].foregroundColor = CharacterColor(COLOR_SPACE_DEFAULT, DEFAULT_FORE_COLOR);
        _image[i].backgroundColor = CharacterColor(COLOR_SPACE_DEFAULT, DEFAULT_BACK_COLOR);
        _image[i].rendition = DEFAULT_RENDITION;
    }
}

void TerminalDisplay::calcGeometry()
{
    _scrollBar->resize(_scrollBar->sizeHint().width(), contentsRect().height());
    int scrollBarWidth = _scrollBar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, _scrollBar) ? 0 : _scrollBar->width();
    switch (_scrollbarLocation) {
    case QTermWidget::NoScrollBar:
        _leftMargin = _leftBaseMargin;
        _contentWidth = contentsRect().width() - 2 * _leftBaseMargin;
        break;
    case QTermWidget::ScrollBarLeft:
        _leftMargin = _leftBaseMargin + scrollBarWidth;
        _contentWidth = contentsRect().width() - 2 * _leftBaseMargin - scrollBarWidth;
        _scrollBar->move(contentsRect().topLeft());
        break;
    case QTermWidget::ScrollBarRight:
        _leftMargin = _leftBaseMargin;
        _contentWidth = contentsRect().width() - 2 * _leftBaseMargin - scrollBarWidth;
        _scrollBar->move(contentsRect().topRight() - QPoint(_scrollBar->width() - 1, 0));
        break;
    }

    _topMargin = _topBaseMargin;
    _contentHeight = contentsRect().height() - 2 * _topBaseMargin + /* mysterious */ 1;

    // (patched) without room for a single character keep the last grid: Plasma
    // makes the view 0 pixels wide for a moment when a widget moves between the
    // desktop and a panel, and wrapping the scrollback to one column for that
    // drops most of it.
    const bool hasRoom = _contentWidth >= _fontWidth && _contentHeight >= qRound(_fontHeight);

    if (!_isFixedSize && (hasRoom || _image.empty())) {
        // ensure that display is always at least one column wide
        _columns = qMax(1, int(_contentWidth / _fontWidth)); // (patched) truncate: a rounded-up last column was clipped
        _usedColumns = qMin(_usedColumns, _columns);

        // ensure that display is always at least one line high
        _lines = qMax(1, _contentHeight / qRound(_fontHeight));
        _usedLines = qMin(_usedLines, _lines);
    }
}

// (patched)
void TerminalDisplay::markExtendedChars(ExtendedCharTable &table) const
{
    table.markUsed(_image);
}

void TerminalDisplay::makeImage()
{
    calcGeometry();

    // confirm that array will be of non-zero size, since the painting code
    // assumes a non-zero array length
    Q_ASSERT(_lines > 0 && _columns > 0);
    Q_ASSERT(_usedLines <= _lines && _usedColumns <= _columns);

    _imageSize = _lines * _columns;

    // We over-commit one character so that we can be more relaxed in dealing with
    // certain boundary conditions: _image[_imageSize] is a valid but unused position
    _image.resize(_imageSize + 1);

    clearImage();
}

// calculate the needed size, this must be synced with calcGeometry()
void TerminalDisplay::setSize(int columns, int lines)
{
    int scrollBarWidth =
        (_scrollBar->isHidden() || _scrollBar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, _scrollBar)) ? 0 : _scrollBar->sizeHint().width();
    int horizontalMargin = 2 * _leftBaseMargin;
    int verticalMargin = 2 * _topBaseMargin;

    QSize newSize = QSize(horizontalMargin + scrollBarWidth + (columns * _fontWidth), verticalMargin + (lines * qRound(_fontHeight)));

    if (newSize != size()) {
        _size = newSize;
        // updateGeometry();
        // TODO Manage geometry change
    }
}

void TerminalDisplay::setFixedSize(int cols, int lins)
{
    _isFixedSize = true;

    // ensure that display is at least one line by one column in size
    _columns = qMax(1, cols);
    _lines = qMax(1, lins);
    _usedColumns = qMin(_usedColumns, _columns);
    _usedLines = qMin(_usedLines, _lines);

    if (!_image.empty()) {
        _image.clear();
        makeImage();
    }
    setSize(cols, lins);
    // QWidget::setFixedSize(_size);
}

QSize TerminalDisplay::sizeHint() const
{
    return _size;
}

/* --------------------------------------------------------------------- */
/*                                                                       */
/* Drag & Drop                                                           */
/*                                                                       */
/* --------------------------------------------------------------------- */

void TerminalDisplay::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasFormat(QLatin1String("text/plain")))
        event->acceptProposedAction();
    if (event->mimeData()->urls().size())
        event->acceptProposedAction();
}

void TerminalDisplay::dropEvent(QDropEvent *event)
{
    // KUrl::List urls = KUrl::List::fromMimeData(event->mimeData());
    QList<QUrl> urls = event->mimeData()->urls();

    QString dropText;
    if (!urls.isEmpty()) {
        // TODO/FIXME: escape or quote pasted things if neccessary...
        qDebug() << "TerminalDisplay: handling urls. It can be broken. Report any errors, please";
        for (int i = 0; i < urls.size(); i++) {
            // KUrl url = KIO::NetAccess::mostLocalUrl( urls[i] , 0 );
            QUrl url = urls[i];

            QString urlText;

            if (url.isLocalFile())
                urlText = url.path();
            else
                urlText = url.toString();

            // in future it may be useful to be able to insert file names with drag-and-drop
            // without quoting them (this only affects paths with spaces in)
            // urlText = KShell::quoteArg(urlText);

            dropText += urlText;

            if (i != urls.size() - 1)
                dropText += QLatin1Char(' ');
        }
    } else {
        dropText = event->mimeData()->text();
    }

    Q_EMIT sendStringToEmu(dropText.toLocal8Bit().constData());
}

void TerminalDisplay::doDrag(const QString &text)
{
    if (text.isEmpty()) { // (patched) output has removed the selection
        dragInfo.state = diNone;
        return;
    }
    dragInfo.state = diDragging;
    dragInfo.dragObject = new QDrag(this);
    QMimeData *mimeData = new QMimeData;
    mimeData->setText(text); // (patched)
    dragInfo.dragObject->setMimeData(mimeData);
    dragInfo.dragObject->exec(Qt::CopyAction);
    // Don't delete the QTextDrag object.  Qt will delete it when it's done with it.
}

void TerminalDisplay::outputSuspended(bool suspended)
{
    _outputSuspendedLabel->setVisible(suspended);
}

uint TerminalDisplay::lineSpacing() const
{
    return _lineSpacing;
}

void TerminalDisplay::setLineSpacing(uint i)
{
    if (i != _lineSpacing) {
        _lineSpacing = i;
        setVTFont(font()); // Trigger an update.
        Q_EMIT lineSpacingChanged();
    }
}

int TerminalDisplay::margin() const
{
    return _topBaseMargin;
}

void TerminalDisplay::setMargin(int i)
{
    _topBaseMargin = i;
    _leftBaseMargin = i;
}

// QMLTermWidget specific functions ///////////////////////////////////////////

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
void TerminalDisplay::geometryChanged(const QRectF &newGeometry, const QRectF &oldGeometry)
#else
void TerminalDisplay::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
#endif
{
    if (newGeometry != oldGeometry) {
        resizeEvent(nullptr);
        update();
    }

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QQuickPaintedItem::geometryChanged(newGeometry, oldGeometry);
#else
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
#endif
}

void TerminalDisplay::update(const QRegion &region)
{
    Q_UNUSED(region);
    // TODO this function might be optimized
    //        const rects = region.rects();
    //        for (QRect rect : rects) {
    //            QQuickPaintedItem::update(rect.adjusted(-1, -1, +1, +1));
    //        }
    QQuickPaintedItem::update(region.boundingRect().adjusted(-1, -1, +1, +1));

    Q_EMIT imagePainted();
}

void TerminalDisplay::update()
{
    QQuickPaintedItem::update(contentsRect());
}

QRect TerminalDisplay::contentsRect() const
{
    return QRect(0, 0, this->width(), this->height());
}

QSize TerminalDisplay::size() const
{
    return QSize(this->width(), this->height());
}

void TerminalDisplay::setSession(TerminalSession *session)
{
    if (m_session != session) {
        //        qDebug() << "SetSession called";
        //        if (m_session)
        //            m_session->removeView(this);

        m_session = session;

        connect(this, &TerminalDisplay::copyAvailable, m_session, &TerminalSession::selectionChanged);
        connect(this, &TerminalDisplay::termGetFocus, m_session, &TerminalSession::termGetFocus);
        connect(this, &TerminalDisplay::termLostFocus, m_session, &TerminalSession::termLostFocus);
        connect(this, &TerminalDisplay::keyPressedSignal, m_session, &TerminalSession::termKeyPressed);

        m_session->addView(this);

        setRandomSeed(m_session->getRandomSeed());
        update();
        Q_EMIT sessionChanged();
    }
}

TerminalSession *TerminalDisplay::getSession()
{
    return m_session;
}

QStringList TerminalDisplay::availableColorSchemes()
{
    QStringList ret;
    const auto colorSchemes = ColorSchemeManager::instance()->allColorSchemes();
    std::transform(colorSchemes.begin(), colorSchemes.end(), std::back_inserter(ret), [](auto cs) {
        return cs->name();
    });
    return ret;
}

void TerminalDisplay::setColorScheme(const QString &name)
{
    if (name != _colorScheme) {
        const ColorScheme *cs = [&, this]() {
            // avoid legacy (int) solution
            if (!availableColorSchemes().contains(name))
                return ColorSchemeManager::instance()->defaultColorScheme();
            else
                return ColorSchemeManager::instance()->findColorScheme(name);
        }();

        if (!cs) {
            qDebug() << "Cannot load color scheme: " << name;
            return;
        }

        setColorTable(cs->getColorTable());

        _colorScheme = name;
        Q_EMIT colorSchemeChanged();
    }
}

QString TerminalDisplay::colorScheme() const
{
    return _colorScheme;
}

void TerminalDisplay::simulateKeyPress(int key, int modifiers, bool pressed, quint32 nativeScanCode, const QString &text)
{
    Q_UNUSED(nativeScanCode);
    QEvent::Type type = pressed ? QEvent::KeyPress : QEvent::KeyRelease;
    QKeyEvent event = QKeyEvent(type, key, (Qt::KeyboardModifier)modifiers, text);
    keyPressedSignal(&event, false);
}

void TerminalDisplay::simulateKeySequence(const QKeySequence &keySequence)
{
    for (int i = 0; i < keySequence.count(); ++i) {
        const Qt::Key key = Qt::Key(keySequence[i].key());
        const Qt::KeyboardModifiers modifiers = Qt::KeyboardModifiers(keySequence[i].keyboardModifiers());
        QKeyEvent eventPress = QKeyEvent(QEvent::KeyPress, key, modifiers, QString());
        keyPressedSignal(&eventPress, false);
    }
}

void TerminalDisplay::simulateWheel(int x, int y, int buttons, int modifiers, QPoint angleDelta)
{
    QPoint pixelDelta; // pixelDelta is optional and can be null.
    QWheelEvent event(QPointF(x, y),
                      mapToGlobal(QPointF(x, y)),
                      pixelDelta,
                      angleDelta,
                      (Qt::MouseButtons)buttons,
                      (Qt::KeyboardModifiers)modifiers,
                      Qt::ScrollBegin,
                      false);
    wheelEvent(&event);
}

void TerminalDisplay::simulateMouseMove(int x, int y, int button, int buttons, int modifiers)
{
    QMouseEvent event(QEvent::MouseMove, QPointF(x, y), (Qt::MouseButton)button, (Qt::MouseButtons)buttons, (Qt::KeyboardModifiers)modifiers);
    mouseMoveEvent(&event);
}

void TerminalDisplay::simulateMousePress(int x, int y, int button, int buttons, int modifiers)
{
    QMouseEvent event(QEvent::MouseButtonPress, QPointF(x, y), (Qt::MouseButton)button, (Qt::MouseButtons)buttons, (Qt::KeyboardModifiers)modifiers);
    mousePressEvent(&event);
}

void TerminalDisplay::simulateMouseRelease(int x, int y, int button, int buttons, int modifiers)
{
    QMouseEvent event(QEvent::MouseButtonRelease, QPointF(x, y), (Qt::MouseButton)button, (Qt::MouseButtons)buttons, (Qt::KeyboardModifiers)modifiers);
    mouseReleaseEvent(&event);
}

void TerminalDisplay::simulateMouseDoubleClick(int x, int y, int button, int buttons, int modifiers)
{
    QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(x, y), (Qt::MouseButton)button, (Qt::MouseButtons)buttons, (Qt::KeyboardModifiers)modifiers);
    mouseDoubleClickEvent(&event);
}

QSize TerminalDisplay::getTerminalSize()
{
    return QSize(_lines, _columns);
}

bool TerminalDisplay::getUsesMouse()
{
    return !usesMouse();
}

int TerminalDisplay::getScrollbarValue()
{
    return _scrollBar->value();
}

int TerminalDisplay::getScrollbarMaximum()
{
    return _scrollBar->maximum();
}

int TerminalDisplay::getScrollbarMinimum()
{
    return _scrollBar->minimum();
}

QSize TerminalDisplay::getFontMetrics()
{
    return QSize(qRound(_fontWidth), qRound(_fontHeight));
}

void TerminalDisplay::setFullCursorHeight(bool val)
{
    if (m_full_cursor_height != val) {
        m_full_cursor_height = val;
        updateCursor(); // (patched) draw the new height now, not at the next focus change
        Q_EMIT fullCursorHeightChanged();
    }
}

bool TerminalDisplay::fullCursorHeight() const
{
    return m_full_cursor_height;
}

void TerminalDisplay::itemChange(ItemChange change, const ItemChangeData &value)
{
    switch (change) {
    case QQuickItem::ItemVisibleHasChanged:
        if (value.boolValue && _screenWindow) {
            if (this->columns() != _screenWindow->columnCount() || this->lines() != _screenWindow->lineCount()) {
                Q_EMIT changedContentSizeSignal(_contentHeight, _contentWidth);
            }
        }
        if (!value.boolValue)
            cancelSelecting(); // (patched)
        break;
    case QQuickItem::ItemSceneChange: // (patched)
        cancelSelecting();
        break;
    default:
        break;
    }

    QQuickPaintedItem::itemChange(change, value);
}

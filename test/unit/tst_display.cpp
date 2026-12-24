// SPDX-License-Identifier: GPL-2.0-or-later
//
// Drawing and the character grid: every column is at round(column * cell
// width), for text, backgrounds, box drawing, the cursor and the mouse.

#include "Emulation.h"
#include "ScreenWindow.h"
#include "Session.h"
#include "TerminalDisplay.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QGlyphRun>
#include <QPaintEngine>
#include <QPainter>
#include <QQuickWindow>
#include <QRawFont>
#include <QSignalSpy>
#include <QTextLayout>
#include <QtTest>

#include <set>
#include <tuple>

using namespace Konsole;

namespace
{
constexpr int Margin = 4;

class Display : public TerminalDisplay
{
public:
    using TerminalDisplay::paint;
    using QQuickItem::setSize;
};

// A view with its session, but no window and no shell.
struct Fixture {
    Display view;
    Session session;
    qreal cellWidth = 0;
    qreal cellHeight = 0;

    explicit Fixture(const QFont &font, int width = 800, int height = 200)
    {
        QObject::connect(&view, &TerminalDisplay::changedFontMetricSignal, &view, [this](qreal h, qreal w) {
            cellHeight = h;
            cellWidth = w;
        });
        session.setCodec(QTextCodec::codecForName("UTF-8"));
        session.setHistoryType(HistoryTypeBuffer(5000));
        view.setMargin(Margin);
        view.setVTFont(font);
        session.setView(&view);
        view.updateImage();
        view.setSize(QSizeF(width, height));
        feed("\x1b[?25l");
    }

    void feed(const QByteArray &output)
    {
        session.emulation()->receiveData(output.constData(), output.size());
        QMetaObject::invokeMethod(session.emulation(), "showBulk");
    }

    int x(int column) const
    {
        return Margin + qRound(column * cellWidth);
    }
    int y(int line) const
    {
        return Margin + qRound(cellHeight) * line;
    }
    QPoint cell(qreal column, int line) const
    {
        return QPoint(int(Margin + column * cellWidth), y(line) + qRound(cellHeight) / 2);
    }

    // The way the scene graph calls paint(): a scaled painter on a plain image.
    QImage grab(qreal scale = 1)
    {
        QImage image(QSizeF(view.width() * scale, view.height() * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter painter(&image);
        painter.scale(scale, scale);
        view.paint(&painter);
        return image;
    }

    QString selected() const
    {
        return view.screenWindow()->selectedText(true);
    }

private:
    Q_DISABLE_COPY(Fixture)
};

// Pure enough red, as in ESC[38;2;255;0;0m; antialiased edges count too.
bool isRed(QRgb pixel)
{
    return qRed(pixel) > qGreen(pixel) + 60 && qRed(pixel) > qBlue(pixel) + 60;
}

QRect redArea(const QImage &image, int top, int bottom)
{
    QRect area;
    for (int y = qMax(0, top); y < qMin(bottom, image.height()); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (isRed(image.pixel(x, y))) {
                area |= QRect(x, y, 1, 1);
            }
        }
    }
    return area;
}

const QByteArray Red = "\x1b[38;2;255;0;0m";
const QByteArray RedBack = "\x1b[48;2;255;0;0m";
const QByteArray Reset = "\x1b[0m";

// A fixed-width font whose cells are not a whole number of pixels wide.
QFont fractionalFont()
{
    for (int size = 9; size < 24; ++size) {
        QFont font(QStringLiteral("monospace"));
        font.setPixelSize(size);
        const qreal width = QFontMetricsF(font).horizontalAdvance(QLatin1Char('x'));
        if (QFontInfo(font).fixedPitch() && qAbs(width - qRound(width)) > 0.1) {
            return font;
        }
    }
    return QFont();
}

// Whether the text is drawn by a font with pictures in colours of their own.
bool isColorText(const QString &text, const QFont &font)
{
    QTextLayout layout(text, font);
    layout.beginLayout();
    layout.createLine();
    layout.endLayout();
    const QList<QGlyphRun> runs = layout.glyphRuns();
    return !runs.isEmpty() && std::all_of(runs.cbegin(), runs.cend(), [](const QGlyphRun &run) {
        const QRawFont raw = run.rawFont();
        return !raw.fontTable("CPAL").isEmpty() || !raw.fontTable("CBLC").isEmpty() || !raw.fontTable("sbix").isEmpty();
    });
}

// Notes the scale and the pen of every text that is drawn.
class TextRecorder : public QPaintDevice, public QPaintEngine
{
public:
    struct Entry {
        QString text;
        qreal scaleX;
        qreal scaleY;
        QRgb pen;
    };
    QList<Entry> entries;

    explicit TextRecorder(QSize size)
        : QPaintEngine(AllFeatures)
        , m_size(size)
    {
    }
    QPaintEngine *paintEngine() const override
    {
        return const_cast<TextRecorder *>(this);
    }
    int metric(PaintDeviceMetric metric) const override
    {
        switch (metric) {
        case PdmWidth:
            return m_size.width();
        case PdmHeight:
            return m_size.height();
        case PdmDpiX:
        case PdmDpiY:
        case PdmPhysicalDpiX:
        case PdmPhysicalDpiY:
            return QGuiApplication::primaryScreen()->logicalDotsPerInchX();
        case PdmDepth:
            return 32;
        default:
            return QPaintDevice::metric(metric);
        }
    }
    bool begin(QPaintDevice *) override
    {
        return true;
    }
    bool end() override
    {
        return true;
    }
    Type type() const override
    {
        return User;
    }
    void updateState(const QPaintEngineState &) override
    {
    }
    void drawPixmap(const QRectF &, const QPixmap &, const QRectF &) override
    {
    }
    void drawPath(const QPainterPath &) override
    {
    }
    void drawPolygon(const QPointF *, int, PolygonDrawMode) override
    {
    }
    void drawTextItem(const QPointF &, const QTextItem &item) override
    {
        entries << Entry{item.text(), painter()->worldTransform().m11(), painter()->worldTransform().m22(), painter()->pen().color().rgb()};
    }

private:
    QSize m_size;
};

QFont proportionalFont()
{
    QFont font(QStringLiteral("sans-serif"));
    font.setPixelSize(15);
    return font;
}
}

class TestDisplay : public QObject
{
    Q_OBJECT

private:
    void fonts()
    {
        QTest::addColumn<QFont>("font");
        QFont whole = proportionalFont();
        QTest::newRow("proportional") << whole;
        const QFont fractional = fractionalFont();
        if (fractional.pixelSize() > 0) {
            QTest::newRow("fractional") << fractional;
        }
    }

private Q_SLOTS:
    void columnsLineUp_data()
    {
        fonts();
    }

    // What comes before a column must not move it.
    void columnsLineUp()
    {
        QFETCH(QFont, font);
        Fixture t(font);
        const QList<QByteArray> prefixes{
            QByteArray(40, '1'),
            QByteArray("\u4e2d").repeated(20),
            QByteArray("\u25bd").repeated(40),
            QByteArray("iW").repeated(20),
            QByteArray("\x1b[32mi\x1b[34mW").repeated(20),
            QByteArray(40, ' '),
        };
        for (const QByteArray &marker : {QByteArray("\u2502"), QByteArray("|"), QByteArray("W")}) {
            t.feed("\x1b[2J\x1b[H");
            for (const QByteArray &prefix : prefixes) {
                t.feed(prefix + Red + marker + Reset + "\r\n");
            }
            const QImage image = t.grab();
            const QRect first = redArea(image, t.y(0), t.y(1));
            QVERIFY(!first.isEmpty());
            for (int line = 0; line < prefixes.size(); ++line) {
                const QRect area = redArea(image, t.y(line), t.y(line + 1));
                QCOMPARE(area.left(), first.left());
                QCOMPARE(area.right(), first.right());
                QVERIFY2(area.left() >= t.x(40) - 1 && area.right() <= t.x(41), qPrintable(QString::number(area.left())));
            }
        }
    }

    void backgroundFillsItsCells_data()
    {
        fonts();
    }

    void backgroundFillsItsCells()
    {
        QFETCH(QFont, font);
        Fixture t(font);
        t.feed("iiii\u4e2d\u4e2dWW" + RedBack + "  \r\n" + Reset + "0123456789" + RedBack + " \x1b[1m ");
        const QImage image = t.grab();
        for (int line = 0; line < 2; ++line) {
            QCOMPARE(redArea(image, t.y(line), t.y(line + 1)), QRect(QPoint(t.x(10), t.y(line)), QPoint(t.x(12) - 1, t.y(line + 1) - 1)));
        }
    }

    // A glyph wider than its cell must not reach the next one.
    void glyphStaysInItsCell()
    {
        Fixture t(proportionalFont());
        t.feed("  " + Red + "W" + Reset + "  \r\n  " + Red + "\u25bd");
        const QImage image = t.grab();
        for (int line = 0; line < 2; ++line) {
            const QRect area = redArea(image, t.y(line), t.y(line + 1));
            QVERIFY(!area.isEmpty());
            QVERIFY(area.left() >= t.x(2) - 1);
            QVERIFY(area.right() <= t.x(3));
        }
    }

    // Characters above U+FFFF, whatever font they come from
    void charactersAboveSixteenBitsStayInTheirCells()
    {
        Fixture t(proportionalFont());
        const QStringList texts{QStringLiteral("\U0001F600"), QStringLiteral("\U00020000"), QStringLiteral("\U000F0001"), QStringLiteral("\U0001F170")};
        const int columns[] = {2, 2, 1, 1};
        for (int i = 0; i < texts.size(); ++i) {
            t.feed("\x1b[" + QByteArray::number(i + 1) + "H  " + RedBack + texts.at(i).toUtf8() + Reset + "|" + Red + "W" + Reset);
        }
        const QImage image = t.grab();
        for (int line = 0; line < texts.size(); ++line) {
            const int end = 2 + columns[line];
            QCOMPARE(image.pixelColor(t.x(2) + 1, t.y(line) + 1), QColor(Qt::red));
            QCOMPARE(image.pixelColor(t.x(end) - 1, t.y(line) + 1), QColor(Qt::red));
            const QRect area = redArea(image, t.y(line), t.y(line + 1));
            QCOMPARE(area.left(), t.x(2));
            QVERIFY(area.right() <= t.x(end + 2));
            // something is drawn, if a font has it, and not into the cells beside it
            bool drawn = QFontMetricsF(proportionalFont()).tightBoundingRect(texts.at(line)).isEmpty();
            for (int y = t.y(line); y < t.y(line + 1); ++y) {
                for (int x = t.x(2); x < t.x(end); ++x) {
                    drawn = drawn || image.pixelColor(x, y) != QColor(Qt::red);
                }
                QCOMPARE(image.pixel(t.x(1) + 1, y), image.pixel(t.x(1) + 1, t.y(0)));
                QCOMPARE(image.pixel(t.x(2) - 2, y), image.pixel(t.x(1) + 1, t.y(0)));
            }
            QVERIFY2(drawn, qPrintable(texts.at(line)));
        }
    }

    // Qt keeps the glyphs of a font in four combinations of scale and pen, and
    // renders pictures in colour again, which is slow, when there are more.
    void colorGlyphsShareTheirScales_data()
    {
        QTest::addColumn<int>("size");
        for (int size = 9; size <= 24; size += 3)
            QTest::addRow("%d pixels", size) << size;
    }

    void colorGlyphsShareTheirScales()
    {
        QFETCH(int, size);
        QFont font(QStringLiteral("monospace"));
        font.setPixelSize(size);
        if (!isColorText(QStringLiteral("\U0001F600"), font))
            QSKIP("needs a font with emoji in colour");
        Fixture t(font, 1600, 1200);
        int color = 0;
        const auto feed = [&](char32_t from, char32_t to, const QString &suffix) {
            for (char32_t c = from; c <= to; ++c)
                t.feed("\x1b[38;5;" + QByteArray::number(16 + ++color % 200) + "m" + (QString::fromUcs4(&c, 1) + suffix).toUtf8());
        };
        feed(0x1F300, 0x1F64F, QString());
        feed(0x2600, 0x27BF, QString());
        feed(0x2600, 0x27BF, QStringLiteral("\u231a\u231a")); // drawn in one go
        feed(0x2600, 0x26FF, QString(QChar(0xfe0f)));
        feed('0', '9', QStringLiteral("\ufe0f\u20e3"));
        feed(0x1F468, 0x1F469, QStringLiteral("\U0001F3FB\U0001F3FC\U0001F3FD"));

        TextRecorder recorder(QSize(1600, 1200));
        QPainter painter(&recorder);
        t.view.paint(&painter);
        painter.end();
        std::set<std::tuple<int, int, QRgb>> kinds;
        int count = 0;
        for (const TextRecorder::Entry &entry : std::as_const(recorder.entries)) {
            if (isColorText(entry.text, font)) {
                kinds.emplace(qRound(entry.scaleX * 1000), qRound(entry.scaleY * 1000), entry.pen);
                ++count;
            }
        }
        QVERIFY2(count > 300, qPrintable(QString::number(count)));
        // the same pen for all, and one scale each for one cell and two cells
        QVERIFY2(kinds.size() <= 3, qPrintable(QString::number(kinds.size())));
    }

    // A font can have a table of colors and use it for some glyphs only. The
    // others are text and have the color of the text, also in inverse video.
    void plainGlyphsOfAColorFont_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("picture");
        QTest::newRow("letter") << QStringLiteral("e") << false;
        QTest::newRow("letter and accent") << QStringLiteral("e\u0301") << false;
        QTest::newRow("check mark") << QStringLiteral("\u2713") << false;
        QTest::newRow("check mark as text") << QStringLiteral("\u2713\ufe0e") << false;
        QTest::newRow("symbols") << QStringLiteral("\u2713\u2717\u2794") << false;
        QTest::newRow("triangle") << QStringLiteral("\u25b6") << false;
        QTest::newRow("star") << QStringLiteral("\u2b50") << true;
        QTest::newRow("face") << QStringLiteral("\U0001F600") << true;
    }

    void plainGlyphsOfAColorFont()
    {
        QFETCH(QString, text);
        QFETCH(bool, picture);
        const int id = QFontDatabase::addApplicationFont(QFINDTESTDATA("colorglyphs.ttf"));
        QVERIFY(id >= 0);
        const auto remove = qScopeGuard([id] {
            QFontDatabase::removeApplicationFont(id);
        });
        QFont font(QFontDatabase::applicationFontFamilies(id).value(0));
        font.setPixelSize(20);
        QVERIFY(QFontInfo(font).exactMatch());

        Fixture t(font);
        t.feed(Red + text.toUtf8() + Reset + "\r\n\r\n\x1b[7m" + text.toUtf8() + Reset);
        const QImage image = t.grab(2);
        const auto count = [&](int line, QColor color) {
            int pixels = 0;
            for (int y = 2 * t.y(line); y < 2 * t.y(line + 1); ++y) {
                for (int x = 2 * t.x(0); x < 2 * t.x(6); ++x)
                    pixels += image.pixelColor(x, y) == color;
            }
            return pixels;
        };
        const auto colors = t.view.colorTable();
        if (picture) {
            QVERIFY(count(0, Qt::blue) > 50);
            QVERIFY(count(0, Qt::yellow) > 50);
            QCOMPARE(count(0, Qt::red), 0);
            QCOMPARE(count(2, Qt::blue), count(0, Qt::blue));
        } else {
            QVERIFY(count(0, Qt::red) > 100);
            QCOMPARE(count(0, colors[DEFAULT_FORE_COLOR].color), 0);
            // inside the first cell, the inverse text has the color of the background
            const QRect cell(2 * t.x(0), 2 * t.y(2), 2 * (t.x(1) - t.x(0)), 2 * qRound(t.cellHeight));
            const QImage inverse = image.copy(cell);
            int shape = 0;
            for (int y = 0; y < inverse.height(); ++y) {
                for (int x = 0; x < inverse.width(); ++x)
                    shape += inverse.pixelColor(x, y) == colors[DEFAULT_BACK_COLOR].color;
            }
            QVERIFY2(shape > 100, qPrintable(QString::number(shape)));
        }
    }

    // Two letters make a flag, counted from the first letter of the row.
    void lettersPairUpToFlags()
    {
        Fixture t(fractionalFont());
        const QByteArray german = "\U0001F1E9\U0001F1EA";
        const QByteArray polish = "\U0001F1F5\U0001F1F1";
        t.feed(german + polish + "\r\n  " + polish + "\r\n  " + polish.first(4) + " " + "\r\n" + polish.first(4) + "\x1b[1m" + polish.last(4));
        const QImage image = t.grab();
        const QRect flag(t.x(2), 0, t.x(4) - t.x(2), t.y(1) - t.y(0));
        QCOMPARE(image.copy(flag.translated(0, t.y(0))), image.copy(flag.translated(0, t.y(1))));
        QVERIFY(image.copy(flag.translated(0, t.y(1))) != image.copy(flag.translated(0, t.y(2))));

        // a repaint that starts in its second half
        QImage again(image.size(), image.format());
        again.fill(Qt::black);
        QPainter painter(&again);
        const QRect part(t.x(3) + 2, t.y(1), 100, t.y(2) - t.y(1));
        painter.setClipRect(part);
        t.view.paint(&painter);
        QCOMPARE(again.copy(part), image.copy(part));
    }

    // An accent belongs to its letter, in the same cell
    void accentsKeepTheGrid()
    {
        Fixture t(fractionalFont());
        t.feed("e\u0301e\u0301e\u0301" + Red + "x" + Reset + "\r\nabc" + Red + "x" + Reset + "\r\n\u250c\u0301" + Red + "\u2500");
        const QImage image = t.grab();
        const QRect cell(t.x(3), 0, t.x(4) - t.x(3), t.y(1) - t.y(0));
        QCOMPARE(image.copy(cell.translated(0, t.y(0))), image.copy(cell.translated(0, t.y(1))));
        QCOMPARE(redArea(image, t.y(2), t.y(3)).left(), t.x(1));
    }

    void boxLinesAreStraight_data()
    {
        QTest::addColumn<qreal>("scale");
        for (const qreal scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
            QTest::addRow("%g", scale) << scale;
        }
    }

    // Straight borders, all of the same width, without gaps between the rows.
    void boxLinesAreStraight()
    {
        QFETCH(qreal, scale);
        const QFont font = fractionalFont();
        Fixture t(font.pixelSize() > 0 ? font : proportionalFont());
        t.feed(Red);
        for (int column = 1; column < 40; column += 3) {
            const QByteArray at = QByteArray::number(column + 1) + "G";
            t.feed("\x1b[H\x1b[2J" + QByteArray("ab").repeated(column / 2) + "\x1b[" + at + "\u252c\r\n\x1b[" + at + "\u2502\r\n" + Reset + "x"
                   + QByteArray(column - 1, ' ') + Red + "\u2502\r\n\x1b[" + at + "\u2534");
            const QImage image = t.grab(scale);
            // Between the horizontal lines of the first and the last row.
            const int top = qRound((t.y(0) + t.cellHeight * 0.75) * scale);
            const int bottom = qRound((t.y(3) + t.cellHeight * 0.25) * scale);
            const QRect line = redArea(image, top, bottom);
            QCOMPARE(line.width(), qRound(scale));
            QCOMPARE(line.height(), bottom - top);
            for (int y = line.top(); y <= line.bottom(); ++y) {
                for (int x = line.left(); x <= line.right(); ++x) {
                    QVERIFY(isRed(image.pixel(x, y)));
                }
            }
        }
    }

    void blocksHaveNoSeams_data()
    {
        boxLinesAreStraight_data();
    }

    void blocksHaveNoSeams()
    {
        QFETCH(qreal, scale);
        const QFont font = fractionalFont();
        Fixture t(font.pixelSize() > 0 ? font : proportionalFont());
        t.feed(Red + QByteArray("\u2588").repeated(20) + "\r\n" + QByteArray("\u258c\u2590").repeated(10) + "\r\n" + QByteArray("\u2588").repeated(20));
        const QImage image = t.grab(scale);
        const QRect all = redArea(image, 0, image.height());
        const int middle = qRound((t.y(1) + t.cellHeight / 2) * scale);
        for (int y = all.top(); y <= all.bottom(); ++y) {
            // The half blocks leave gaps by design, except at the edges of a pair.
            if (qAbs(y - middle) < t.cellHeight * scale / 2 + 2) {
                continue;
            }
            for (int x = all.left(); x <= all.right(); ++x) {
                QVERIFY2(image.pixel(x, y) == qRgb(255, 0, 0), qPrintable(QStringLiteral("%1,%2").arg(x).arg(y)));
            }
        }
        QVERIFY(qAbs(all.width() - 20 * t.cellWidth * scale) <= scale + 1);
    }

    void blocksCoverTheBackground_data()
    {
        boxLinesAreStraight_data();
    }

    // Blocks and backgrounds round the edges of a cell in the same way.
    void blocksCoverTheBackground()
    {
        QFETCH(qreal, scale);
        const QFont font = fractionalFont();
        Fixture t(font.pixelSize() > 0 ? font : proportionalFont());
        for (int column = 1; column < 20; ++column) {
            t.feed("\x1b[2J\x1b[2;" + QByteArray::number(column) + "H" + RedBack + "\x1b[38;2;0;0;255m\u2588" + Reset);
            const QImage image = t.grab(scale);
            QVERIFY(redArea(image, 0, image.height()).isEmpty());
        }
    }

    // The box drawing and block characters all draw something, in their cell.
    void everyBoxCharacterIsDrawn()
    {
        Fixture t(proportionalFont());
        for (char16_t c = 0x2500; c < 0x25a0; ++c) {
            t.feed("\x1b[2J\x1b[2;4H" + Red + QString(QChar(c)).toUtf8());
            const QImage image = t.grab();
            QRect area = redArea(image, 0, image.height());
            if (c == 0x2591) { // light shade: too dark to count as red
                area = QRect(t.x(3), t.y(1), 1, 1);
                QVERIFY(image.pixel(area.topLeft()) != image.pixel(t.x(6), t.y(1)));
            }
            QVERIFY2(!area.isEmpty(), qPrintable(QString::number(c, 16)));
            QVERIFY2(QRect(QPoint(t.x(3), t.y(1)), QPoint(t.x(4) - 1, t.y(2) - 1)).contains(area), qPrintable(QString::number(c, 16)));
        }
    }

    void faintTextIsDimmed()
    {
        Fixture t(proportionalFont());
        const auto brightest = [&t](const QByteArray &output) {
            t.feed("\x1b[0m\x1b[2J\x1b[H\x1b[38;2;240;240;240m\x1b[48;2;0;0;0m" + output);
            const QImage image = t.grab();
            int value = 0;
            for (int y = t.y(0); y < t.y(1); ++y) {
                for (int x = t.x(0); x < t.x(4); ++x) {
                    value = qMax(value, qRed(image.pixel(x, y)));
                }
            }
            return value;
        };
        const int normal = brightest("HHHH");
        QVERIFY(normal > 200);
        const int faint = brightest("\x1b[2mHHHH");
        QVERIFY2(faint > normal / 2 && faint < normal * 3 / 4, qPrintable(QString::number(faint)));
        QCOMPARE(brightest("\x1b[2m\u2588\u2588\u2588\u2588"), 160);
        QCOMPARE(brightest("\x1b[2;22mHHHH"), normal);
    }

    void programSetsCursorShape()
    {
        using Shape = Emulation::KeyboardCursorShape;
        Fixture t(proportionalFont());
        t.view.setKeyboardCursorShape(Shape::UnderlineCursor);
        const QByteArray show = "\x1b[2J\x1b[H\x1b[?25h" + Red + " \r";
        const auto cursor = [&t, &show] {
            t.feed(show);
            const QRect area = redArea(t.grab(), t.y(0), t.y(1));
            // A line at the bottom, a line at the left, or a box around the cell.
            return area.height() == 1 ? Shape::UnderlineCursor : area.width() == 1 ? Shape::IBeamCursor : Shape::BlockCursor;
        };
        QCOMPARE(cursor(), Shape::UnderlineCursor);
        t.feed("\x1b[6 q");
        QCOMPARE(cursor(), Shape::IBeamCursor);
        t.feed("\x1b[1 q");
        QCOMPARE(cursor(), Shape::BlockCursor);
        t.feed("\x1b[0 q");
        QCOMPARE(cursor(), Shape::UnderlineCursor);
        t.feed("\x1b[5 q");
        // The setting can change meanwhile, and comes back with a reset.
        t.view.setKeyboardCursorShape(Shape::BlockCursor);
        QCOMPARE(cursor(), Shape::IBeamCursor);
        t.feed("\x1b"
               "c");
        QCOMPARE(cursor(), Shape::BlockCursor);
        t.feed("\x1b[3 q");
        QCOMPARE(cursor(), Shape::UnderlineCursor);
        t.feed("\x1b[0 q");
        QCOMPARE(cursor(), Shape::BlockCursor);
    }

    // A program can stop the cursor from blinking, but not make it blink.
    void userDecidesOnBlinking()
    {
        const int flashTime = QApplication::cursorFlashTime();
        QApplication::setCursorFlashTime(100);
        const auto restore = qScopeGuard([flashTime] {
            QApplication::setCursorFlashTime(flashTime);
        });

        QQuickWindow window;
        Fixture t(proportionalFont());
        t.view.setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        t.view.forceActiveFocus();
        QTRY_VERIFY(t.view.hasActiveFocus());
        QTest::qWait(100); // the output timers
        QSignalSpy repaints(&t.view, &TerminalDisplay::imagePainted);
        const auto blinks = [&](const QByteArray &output) {
            t.feed(output);
            QTest::qWait(100);
            repaints.clear();
            QTest::qWait(300);
            return repaints.size() > 1;
        };
        QVERIFY(!blinks("\x1b[5 q"));
        QVERIFY(!blinks("\x1b[0 q"));
        t.view.setBlinkingCursor(true);
        QVERIFY(blinks(""));
        QVERIFY(!blinks("\x1b[6 q"));
        QVERIFY(t.view.blinkingCursor()); // still the user's setting
        QVERIFY(blinks("\x1b[5 q"));
        QVERIFY(!blinks("\x1b[2 q"));
        QVERIFY(blinks("\x1b[0 q"));
        t.view.setParentItem(nullptr);
    }

    void doubleClickUsesTheCellUnderTheMouse_data()
    {
        fonts();
    }

    void doubleClickUsesTheCellUnderTheMouse()
    {
        QFETCH(QFont, font);
        for (const auto &[column, word] : std::initializer_list<std::pair<qreal, const char *>>{
                 {0.2, "alpha"}, {4.3, "alpha"}, {4.8, "alpha"}, {6.2, "beta"}, {9.8, "beta"}, {15.8, "gamma"}, {18.8, "\u4e2d"}}) {
            Fixture t(font);
            t.feed("alpha beta gamma |\u4e2d|");
            const QPoint at = t.cell(column, 0);
            t.view.simulateMousePress(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
            t.view.simulateMouseRelease(at.x(), at.y(), Qt::LeftButton, 0, 0);
            t.view.simulateMouseDoubleClick(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
            QCOMPARE(t.selected(), QString::fromUtf8(word));
        }
    }

    void doubleClickAndDragSelectsWords()
    {
        Fixture t(proportionalFont());
        t.feed("alpha beta gamma");
        const QPoint from = t.cell(1.2, 0);
        t.view.simulateMouseDoubleClick(from.x(), from.y(), Qt::LeftButton, Qt::LeftButton, 0);
        for (const qreal column : {6.2, 9.8}) {
            const QPoint to = t.cell(column, 0);
            t.view.simulateMouseMove(to.x(), to.y(), Qt::NoButton, Qt::LeftButton, 0);
            QCOMPARE(t.selected(), QStringLiteral("alpha beta"));
        }
    }

    void mouseReportsTheCellUnderTheMouse_data()
    {
        fonts();
    }

    void mouseReportsTheCellUnderTheMouse()
    {
        QFETCH(QFont, font);
        Fixture t(font);
        t.feed("\x1b[?1000h");
        QSignalSpy spy(&t.view, &TerminalDisplay::mouseSignal);
        const int columns = t.view.columns();
        for (const qreal column : {0.2, 0.8, 10.2, 10.8, columns - 0.8, columns - 0.2, columns + 0.4}) {
            const QPoint at = t.cell(column, 1);
            const int expected = qMin(int(column), columns - 1) + 1;
            t.view.simulateMousePress(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
            t.view.simulateMouseRelease(at.x(), at.y(), Qt::LeftButton, 0, 0);
            t.view.simulateWheel(at.x(), at.y(), 0, 0, QPoint(0, 120));
            QCOMPARE(spy.size(), 3);
            for (const auto &arguments : spy) {
                QCOMPARE(arguments.at(1).toInt(), expected);
                QCOMPARE(arguments.at(2).toInt(), 2);
            }
            spy.clear();
        }
    }

    void dragSelectsWholeRow_data()
    {
        fonts();
    }

    void dragSelectsWholeRow()
    {
        QFETCH(QFont, font);
        Fixture t(font);
        const QString row = QStringLiteral("x").repeated(t.view.columns() - 3) + QStringLiteral("END");
        t.feed(row.toUtf8());
        const QPoint from = t.cell(0.2, 0);
        for (const int right : {t.x(t.view.columns()) - 1, int(t.view.width()) - 1, int(t.view.width()) + 50}) {
            t.view.simulateMousePress(from.x(), from.y(), Qt::LeftButton, Qt::LeftButton, 0);
            t.view.simulateMouseMove(from.x() + 30, from.y(), Qt::NoButton, Qt::LeftButton, 0);
            t.view.simulateMouseMove(right, from.y(), Qt::NoButton, Qt::LeftButton, 0);
            t.view.simulateMouseRelease(right, from.y(), Qt::LeftButton, 0, 0);
            QCOMPARE(t.selected(), row);
            t.view.screenWindow()->clearSelection();
        }
    }

    // A rectangle (Ctrl+Alt) that is drawn upwards to the right edge.
    void dragSelectsLastColumnsAsRectangle()
    {
        Fixture t(proportionalFont());
        const int columns = t.view.columns();
        t.feed(QByteArray(columns - 3, 'a') + "ABC" + QByteArray(columns - 3, 'd') + "DEF");
        const QPoint from = t.cell(columns - 3 + 0.2, 1);
        const int modifiers = Qt::ControlModifier | Qt::AltModifier;
        t.view.simulateMousePress(from.x(), from.y(), Qt::LeftButton, Qt::LeftButton, modifiers);
        t.view.simulateMouseMove(int(t.view.width()) - 1, t.cell(0, 0).y(), Qt::NoButton, Qt::LeftButton, modifiers);
        QVERIFY2(t.selected().contains(QLatin1String("ABC")) && t.selected().contains(QLatin1String("DEF")), qPrintable(t.selected()));
        QVERIFY(!t.selected().contains(QLatin1Char('a')) && !t.selected().contains(QLatin1Char('d')));
    }

    // Dragging rounds to the nearest gap between two characters.
    void dragRoundsToTheNearestGap()
    {
        const QFont fractional = fractionalFont();
        Fixture t(fractional.pixelSize() > 0 ? fractional : proportionalFont());
        t.feed("0123456789");
        const auto drag = [&t](qreal from, qreal to) {
            t.view.screenWindow()->clearSelection();
            const QPoint a = t.cell(from, 0);
            const QPoint b = t.cell(to, 0);
            t.view.simulateMousePress(a.x(), a.y(), Qt::LeftButton, Qt::LeftButton, 0);
            t.view.simulateMouseMove(b.x(), b.y(), Qt::NoButton, Qt::LeftButton, 0);
            t.view.simulateMouseRelease(b.x(), b.y(), Qt::LeftButton, 0, 0);
            return t.selected();
        };
        QCOMPARE(drag(2.2, 5.8), QStringLiteral("2345"));
        QCOMPARE(drag(2.8, 5.2), QStringLiteral("34"));
        QCOMPARE(drag(5.8, 2.2), QStringLiteral("2345"));
        QCOMPARE(drag(5.2, 2.8), QStringLiteral("34"));
        QCOMPARE(drag(2.2, 2.4), QString());
    }

    // Plasma gives a widget that moves into a panel no width for a moment.
    void emptySizeKeepsTheGrid()
    {
        Fixture t(proportionalFont());
        for (int i = 0; i < 3000; ++i) {
            t.feed("line " + QByteArray::number(i) + " with some text\r\n");
        }
        const int columns = t.view.columns();
        const int lines = t.view.lines();
        const int all = t.view.screenWindow()->lineCount();
        for (const QSizeF size : {QSizeF(0, 200), QSizeF(800, 0), QSizeF(0, 0), QSizeF(2 * Margin, 200)}) {
            t.view.setSize(size);
            QTest::qWait(1); // for the output timers
            QCOMPARE(t.view.columns(), columns);
            QCOMPARE(t.view.lines(), lines);
        }
        t.view.setSize(QSizeF(800, 200));
        QCOMPARE(t.view.columns(), columns);
        QCOMPARE(t.view.screenWindow()->lineCount(), all);
        // A small size that fits a few cells is a real one.
        t.view.setSize(QSizeF(100, 60));
        QCOMPARE(t.view.columns(), int((100 - 2 * Margin) / t.cellWidth));
    }

    // Sizes at which the grid has almost no room must not crash.
    void tinyViews()
    {
        Fixture t(proportionalFont());
        for (int size = 40; size >= 0; --size) {
            t.view.setSize(QSizeF(size, size));
            t.feed("\u4e2d\u2588\u25bdW\u256c\r\n");
            t.view.simulateMousePress(size, size, Qt::LeftButton, Qt::LeftButton, 0);
            t.view.simulateMouseMove(size + 5, size + 5, Qt::NoButton, Qt::LeftButton, 0);
            t.view.simulateMouseRelease(size, size, Qt::LeftButton, 0, 0);
            if (size > 0) {
                t.grab(1.5);
            }
        }
    }
};

QTEST_MAIN(TestDisplay)
#include "tst_display.moc"

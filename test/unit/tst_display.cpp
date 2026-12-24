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
#include <QPainter>
#include <QSignalSpy>
#include <QtTest>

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

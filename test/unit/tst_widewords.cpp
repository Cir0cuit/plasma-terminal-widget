// SPDX-License-Identifier: GPL-2.0-or-later
//
// Selecting words with double-width characters, as in Chinese, Japanese and
// Korean text: both cells of such a character belong to its word.

#include "Emulation.h"
#include "ScreenWindow.h"
#include "Session.h"
#include "TerminalDisplay.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QtTest>

using namespace Konsole;

namespace
{
class Display : public TerminalDisplay
{
public:
    using QQuickItem::setSize;
};

const QString First = QStringLiteral("ab\u4e2d\u6587\u5b57" "cd"); // cells 2 to 11
const QString Second = QStringLiteral("\u65e5\u672c\u8a9e"); // cells 13 to 18
const QString Line = QStringLiteral("x ") + First + QLatin1Char(' ') + Second + QStringLiteral(" y");

// The size whose cells are closest to a whole number of pixels wide, so that
// the position of a cell does not depend on how widths are rounded.
QFont evenFont()
{
    QFont best = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    qreal smallest = 1;
    for (int size = 12; size <= 30; ++size) {
        QFont font = best;
        font.setPixelSize(size);
        const qreal width = QFontMetricsF(font).horizontalAdvance(QLatin1Char('x'));
        if (qAbs(width - qRound(width)) < smallest) {
            smallest = qAbs(width - qRound(width));
            best = font;
        }
    }
    return best;
}

// A view with its session, but no window and no shell.
struct Fixture {
    Display view;
    Session session;
    qreal cellWidth = 0;
    qreal cellHeight = 0;

    Fixture()
    {
        QObject::connect(&view, &TerminalDisplay::changedFontMetricSignal, &view, [this](qreal h, qreal w) {
            cellHeight = h;
            cellWidth = w;
        });
        session.setCodec(QTextCodec::codecForName("UTF-8"));
        view.setVTFont(evenFont());
        session.setView(&view);
        view.updateImage();
        view.setSize(QSizeF(800, 200));
        const QByteArray output = Line.toUtf8();
        session.emulation()->receiveData(output.constData(), output.size());
        QMetaObject::invokeMethod(session.emulation(), "showBulk");
    }

    // In the left half of the cell, where rounding to an edge finds it too.
    QPoint cell(int column) const
    {
        return QPoint(view.margin() + qRound((column + 0.3) * cellWidth), view.margin() + qRound(cellHeight) / 2);
    }

    void doubleClick(int column)
    {
        press(column);
        const QPoint at = cell(column);
        view.simulateMouseRelease(at.x(), at.y(), Qt::LeftButton, Qt::NoButton, 0);
        view.simulateMouseDoubleClick(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
    }

    void press(int column)
    {
        const QPoint at = cell(column);
        view.simulateMousePress(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
    }

    void dragTo(int column)
    {
        const QPoint at = cell(column);
        view.simulateMouseMove(at.x(), at.y(), Qt::NoButton, Qt::LeftButton, 0);
    }

    QString selected() const
    {
        return view.screenWindow()->selectedText(true);
    }

private:
    Q_DISABLE_COPY(Fixture)
};
}

class TestWideWords : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void doubleClick()
    {
        for (int cell = 2; cell <= 11; ++cell) {
            Fixture t;
            t.doubleClick(cell);
            QCOMPARE(t.selected(), First);
        }
        for (int cell = 13; cell <= 18; ++cell) {
            Fixture t;
            t.doubleClick(cell);
            QCOMPARE(t.selected(), Second);
        }
        Fixture t;
        t.doubleClick(12);
        QCOMPARE(t.selected(), QStringLiteral(" "));
    }

    // Letters above U+FFFF belong to words, an emoji is a word of its own.
    void doubleClickAboveSixteenBits()
    {
        const QStringList words{QStringLiteral("ab\U00020000\u4e2d"), QStringLiteral("\U0001F600\U0001F600"), QStringLiteral("\U0001F680"), QStringLiteral("cd")};
        const QList<int> ends{6, 10, 12, 14};
        for (int cell = 0; cell < 14; ++cell) {
            Fixture t;
            const QByteArray output = "\x1b[2J\x1b[H" + words.join(QString()).toUtf8();
            t.session.emulation()->receiveData(output.constData(), output.size());
            QMetaObject::invokeMethod(t.session.emulation(), "showBulk");
            t.doubleClick(cell);
            const int word = std::upper_bound(ends.cbegin(), ends.cend(), cell) - ends.cbegin();
            QCOMPARE(t.selected(), words.at(word));
        }
    }

    // A double click held and dragged on adds whole words.
    void dragOnByWords()
    {
        const QString both = First + QLatin1Char(' ') + Second;
        for (int cell = 13; cell <= 18; ++cell) {
            Fixture t;
            t.doubleClick(3);
            t.dragTo(cell);
            QCOMPARE(t.selected(), both);
        }
        for (int cell = 2; cell <= 11; ++cell) {
            Fixture t;
            t.doubleClick(15);
            t.dragTo(cell);
            QCOMPARE(t.selected(), both);
        }
    }

    // The mode in which a triple click selects from the word to the end.
    void tripleClickFromTheWord()
    {
        for (int cell = 2; cell <= 11; ++cell) {
            Fixture t;
            t.view.setTripleClickMode(TerminalDisplay::SelectForwardsFromCursor);
            t.doubleClick(cell);
            t.press(cell);
            QCOMPARE(t.selected().trimmed(), Line.mid(2));
        }
    }
};

QTEST_MAIN(TestWideWords)
#include "tst_widewords.moc"

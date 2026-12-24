// SPDX-License-Identifier: GPL-2.0-or-later
//
// Selecting text with the mouse: what is copied, and that a selection stays on
// its text while output arrives.

#include "Emulation.h"
#include "ScreenWindow.h"
#include "Session.h"
#include "TerminalDisplay.h"

#include <QDrag>
#include <QMimeData>
#include <QSignalSpy>
#include <QtTest>

using namespace Konsole;

namespace
{
constexpr int Margin = 4;

class Display : public TerminalDisplay
{
public:
    using QQuickItem::setSize;
    using QQuickItem::mouseUngrabEvent;
    using TerminalDisplay::setCtrlDrag;
};

// A view of the given size with its session, but no window and no shell.
struct Fixture {
    Display view;
    Session session;
    qreal cellWidth = 0;
    int cellHeight = 0;

    Fixture(int columns, int lines, int scrollback = 1000)
    {
        QObject::connect(&view, &TerminalDisplay::changedFontMetricSignal, &view, [this](qreal h, qreal w) {
            cellHeight = qRound(h);
            cellWidth = w;
        });
        session.setCodec(QTextCodec::codecForName("UTF-8"));
        if (scrollback > 0) {
            session.setHistoryType(HistoryTypeBuffer(scrollback));
        } else {
            session.setHistoryType(HistoryTypeNone());
        }
        view.setMargin(Margin);
        QFont font(QStringLiteral("monospace"));
        font.setPixelSize(12);
        view.setVTFont(font);
        view.setCtrlDrag(true);
        session.setView(&view);
        view.updateImage();
        resize(columns, lines);
    }

    void resize(int columns, int lines)
    {
        view.setSize(QSizeF(2 * Margin + qCeil(columns * cellWidth) + 1, 2 * Margin + lines * cellHeight));
        feed("");
        QCOMPARE(view.columns(), columns);
        QCOMPARE(view.lines(), lines);
    }

    void feed(const QByteArray &output)
    {
        session.emulation()->receiveData(output.constData(), output.size());
        QMetaObject::invokeMethod(session.emulation(), "showBulk");
    }

    // Prints "line<first>" to "line<last>"; the cursor stays behind the last one.
    void feedLines(int first, int last)
    {
        for (int i = first; i <= last; ++i) {
            feed("\r\nline" + QByteArray::number(i));
        }
    }

    // The row of the window that starts with this text.
    int row(const QString &text)
    {
        const auto image = view.screenWindow()->getImage();
        const int columns = view.screenWindow()->windowColumns();
        for (int line = 0; line < view.screenWindow()->windowLines(); ++line) {
            QString row;
            for (int column = 0; column < columns; ++column) {
                row += image[line * columns + column].character;
            }
            if (row.trimmed() == text) {
                return line;
            }
        }
        return -100;
    }

    // 'column' counts the gaps between characters: 2 is the one after the second.
    QPoint gap(int column, int line) const
    {
        return QPoint(qRound(Margin + column * cellWidth), Margin + cellHeight * line + cellHeight / 2);
    }
    QPoint cell(int column, int line) const
    {
        return QPoint(int(Margin + (column + 0.5) * cellWidth), gap(0, line).y());
    }

    void press(QPoint at, int modifiers = 0)
    {
        view.simulateMousePress(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, modifiers);
    }
    void move(QPoint at, int modifiers = 0)
    {
        view.simulateMouseMove(at.x(), at.y(), Qt::NoButton, Qt::LeftButton, modifiers);
    }
    void release(QPoint at, int modifiers = 0)
    {
        view.simulateMouseRelease(at.x(), at.y(), Qt::LeftButton, 0, modifiers);
    }
    void click(QPoint at, int modifiers = 0)
    {
        press(at, modifiers);
        release(at, modifiers);
    }
    void doubleClick(QPoint at)
    {
        click(at);
        press(at);
        view.simulateMouseDoubleClick(at.x(), at.y(), Qt::LeftButton, Qt::LeftButton, 0);
    }
    void tripleClick(QPoint at)
    {
        doubleClick(at);
        release(at);
        press(at);
    }
    QString drag(QPoint from, QPoint to, int modifiers = 0)
    {
        press(from, modifiers);
        move(to, modifiers);
        const QString text = selected();
        release(to, modifiers);
        return text;
    }

    QString selected() const
    {
        return view.screenWindow()->selectedText(true);
    }

private:
    Q_DISABLE_COPY(Fixture)
};

QString lines(int first, int last)
{
    QStringList result;
    for (int i = first; i <= last; ++i) {
        result << QStringLiteral("line%1").arg(i);
    }
    return result.join(QLatin1Char('\n'));
}
}

class TestSelection : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void copyVeryLongLines()
    {
        // On the screen, then in the scrollback.
        Fixture t(3000, 3);
        const QString row = QStringLiteral("0123456789").repeated(300);
        t.feed(row.toUtf8() + "\r\nend");
        QCOMPARE(t.drag(t.gap(0, 0), t.gap(3, 1)), row + QStringLiteral("\nend"));
        t.feed("\r\n\r\n\r\n");
        t.view.screenWindow()->scrollTo(0);
        t.view.updateImage();
        QCOMPARE(t.drag(t.gap(0, 0), t.gap(3, 1)), row + QStringLiteral("\nend"));
    }

    // Ctrl joins the lines, but not the words at their ends.
    void joinLines()
    {
        Fixture t(20, 8);
        t.feed("one\r\ntwo\r\nabcdefghijklmnopqrstuvwxyz\r\nend");
        t.press(t.gap(0, 0), Qt::ControlModifier);
        t.move(t.gap(3, 4), Qt::ControlModifier);
        QCOMPARE(t.view.screenWindow()->selectedText(false), QStringLiteral("one two abcdefghijklmnopqrstuvwxyz end"));
    }

    // Which rows belong to one line has to be known after scrolling, too.
    void wrappedLinesAfterScrolling()
    {
        Fixture t(20, 4);
        const QString word = QStringLiteral("abcdefghijklmnopqrstuvwxyz");
        t.feed(word.toUtf8() + "\r\none\r\ntwo\r\nthree\r\nfour\r\nfive");
        t.view.screenWindow()->scrollTo(0);
        t.view.updateImage();
        t.doubleClick(t.cell(2, 1));
        QCOMPARE(t.selected(), word);
        t.release(t.cell(2, 1));
        t.press(t.cell(2, 1));
        QCOMPARE(t.selected(), word + QLatin1Char('\n'));
    }
};

QTEST_MAIN(TestSelection)
#include "tst_selection.moc"

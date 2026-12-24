// SPDX-License-Identifier: GPL-2.0-or-later
//
// Selecting text with the mouse: what is copied, and that a selection stays on
// its text while output arrives.

#include "Emulation.h"
#include "Screen.h"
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

    void blockSelection_data()
    {
        QTest::addColumn<QPoint>("from");
        QTest::addColumn<QPoint>("to");
        QTest::newRow("down right") << QPoint(2, 0) << QPoint(5, 4);
        QTest::newRow("down left") << QPoint(5, 0) << QPoint(2, 4);
        QTest::newRow("up right") << QPoint(2, 4) << QPoint(5, 0);
        QTest::newRow("up left") << QPoint(5, 4) << QPoint(2, 0);
    }

    // One row of text for every row of the rectangle, also in a wrapped line.
    void blockSelection()
    {
        QFETCH(QPoint, from);
        QFETCH(QPoint, to);
        Fixture t(20, 8);
        t.feed("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n\r\nabcdefg");
        const int modifiers = Qt::ControlModifier | Qt::AltModifier;
        QCOMPARE(t.drag(t.gap(from.x(), from.y()), t.gap(to.x(), to.y()), modifiers), QStringLiteral("cde\nwxy\nQRS\n\ncde"));
        // Without width there is nothing in it.
        QCOMPARE(t.drag(t.gap(3, 0), t.gap(3, 4), modifiers), QString());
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

    void draggingWhileOutputArrives_data()
    {
        QTest::addColumn<int>("scrollback");
        QTest::addColumn<bool>("scrolledUp");
        QTest::newRow("room in the scrollback") << 1000 << false;
        QTest::newRow("full scrollback") << 20 << false;
        QTest::newRow("room, scrolled up") << 1000 << true;
        QTest::newRow("full, scrolled up") << 40 << true;
        QTest::newRow("no scrollback") << 0 << false;
    }

    // The start stays at the text that was under the mouse when it was pressed.
    void draggingWhileOutputArrives()
    {
        QFETCH(int, scrollback);
        QFETCH(bool, scrolledUp);
        for (const int output : {0, 1, 3, 5}) {
            for (const auto &[from, to] : {std::pair(94, 97), std::pair(97, 94)}) {
                Fixture t(20, 12, scrollback);
                t.feedLines(1, 100);
                if (scrolledUp) {
                    t.view.screenWindow()->scrollBy(ScreenWindow::ScrollLines, -2);
                    t.view.screenWindow()->setTrackOutput(false);
                    t.view.updateImage();
                }
                const QString first = QStringLiteral("line%1").arg(from);
                const QString last = QStringLiteral("line%1").arg(to);
                const int startColumn = from < to ? 0 : 6;
                const int endColumn = from < to ? 6 : 0;
                t.press(t.gap(startColumn, t.row(first)));
                t.move(t.gap(3, t.row(first)));
                const int halfway = (from + to) / 2;
                for (int i = 0; i < output; ++i) {
                    t.feedLines(101 + i, 101 + i);
                    t.move(t.gap(3, t.row(QStringLiteral("line%1").arg(halfway))));
                }
                const QPoint end = t.gap(endColumn, t.row(last));
                t.move(end);
                t.release(end);
                QCOMPARE(t.selected(), lines(94, 97));
            }
        }
    }

    void draggingWordsAndLinesWhileOutputArrives()
    {
        for (const int scrollback : {0, 15, 1000}) {
            Fixture t(20, 12, scrollback);
            t.feedLines(1, 100);
            t.doubleClick(t.cell(2, t.row(QStringLiteral("line96"))));
            t.feedLines(101, 104);
            t.move(t.cell(2, t.row(QStringLiteral("line94"))));
            QCOMPARE(t.selected(), lines(94, 96));
            t.move(t.cell(2, t.row(QStringLiteral("line98"))));
            QCOMPARE(t.selected(), lines(96, 98));
            t.release(t.cell(2, 0));

            t.tripleClick(t.cell(2, t.row(QStringLiteral("line99"))));
            t.feedLines(105, 107);
            t.move(t.cell(2, t.row(QStringLiteral("line98"))));
            QCOMPARE(t.selected(), lines(98, 99) + QLatin1Char('\n'));
            t.move(t.cell(2, t.row(QStringLiteral("line102"))));
            QCOMPARE(t.selected(), lines(99, 102) + QLatin1Char('\n'));
            t.release(t.cell(2, 0));
        }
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

    // What was pressed on has gone: the selection starts with the oldest line.
    void draggingFromTextThatIsGone()
    {
        for (const int scrollback : {0, 5}) {
            Fixture t(20, 6, scrollback);
            t.feedLines(1, 50);
            t.press(t.gap(2, 0));
            t.feedLines(51, 70);
            t.move(t.gap(6, t.row(QStringLiteral("line68"))));
            QCOMPARE(t.selected(), lines(65 - scrollback, 68));
        }
    }

    // A part of the screen that scrolls, as with a status line above and below.
    void draggingInAScrollRegion()
    {
        for (const QByteArray &region : {QByteArray("\x1b[1;8r"), QByteArray("\x1b[2;8r")}) {
            Fixture t(20, 10);
            t.feed("\x1b[2J" + region + "\x1b[10;1Hstatus\x1b[8;1H");
            t.feedLines(1, 20);
            t.press(t.gap(0, t.row(QStringLiteral("line17"))));
            t.move(t.gap(2, t.row(QStringLiteral("line18"))));
            t.feedLines(21, 22);
            t.move(t.gap(6, t.row(QStringLiteral("line19"))));
            QCOMPARE(t.selected(), lines(17, 19));
            t.release(t.gap(6, 0));
            // The line below the region does not move with it.
            const int status = t.row(QStringLiteral("status"));
            t.press(t.gap(6, status));
            t.feedLines(23, 25);
            t.move(t.gap(0, status));
            QCOMPARE(t.selected(), QStringLiteral("status"));
        }
    }

    // A redrawn line removes the selection, but not the end of the drag.
    void draggingOverARedrawnLine()
    {
        Fixture t(20, 12);
        t.feedLines(1, 5);
        t.feed("\r\nprogress 1%");
        const QPoint from = t.gap(0, t.row(QStringLiteral("line2")));
        const QPoint to = t.gap(5, t.row(QStringLiteral("line4")));
        t.press(from);
        t.move(t.gap(5, t.row(QStringLiteral("progress 1%"))));
        t.feed("\rprogress 2%");
        QCOMPARE(t.selected(), QString());
        t.move(to);
        QCOMPARE(t.selected(), lines(2, 4));
        t.release(to);
        QCOMPARE(t.selected(), lines(2, 4));
        // A finished selection still goes with its text.
        t.feed("\x1b[H\x1b[J");
        QCOMPARE(t.selected(), QString());
        t.move(to);
        QCOMPARE(t.selected(), QString());
    }

    // The position is meaningless after these, so nothing must be selected.
    void draggingAfterTheScreenChanged()
    {
        const QList<std::function<void(Fixture &)>> changes{
            [](Fixture &t) {
                t.feed("\x1b[?1049h\x1b[Hother");
            },
            [](Fixture &t) {
                t.resize(30, 12);
            },
            [](Fixture &t) {
                t.session.emulation()->clearHistory();
                t.feed("");
            },
        };
        for (const auto &change : changes) {
            Fixture t(20, 12);
            t.feedLines(1, 40);
            t.press(t.gap(0, 5));
            t.move(t.gap(3, 6));
            change(t);
            t.view.screenWindow()->clearSelection();
            t.move(t.gap(3, 8));
            QCOMPARE(t.selected(), QString());
            t.release(t.gap(3, 8));
            t.click(t.gap(5, 9), Qt::ShiftModifier);
            QCOMPARE(t.selected(), QString());
        }
    }

    // Back at the start there is nothing left to select.
    // The third click comes after a zoom and before the view knows the new rows.
    void tripleClickRightAfterZooming()
    {
        Fixture t(20, 6);
        // one long line, which goes on below the last row of the view
        t.feed(QByteArray(20 * 60, 'x'));
        t.view.screenWindow()->setTrackOutput(false);
        t.view.screenWindow()->scrollTo(0);
        t.feed("");
        const QPoint at = t.cell(3, 2);
        t.doubleClick(at);
        t.release(at);
        QFont font = t.view.getVTFont();
        font.setPixelSize(5);
        t.view.setVTFont(font);
        QVERIFY(t.view.lines() > 12);
        t.press(at);
        QVERIFY(t.view.screenWindow()->screen()->hasSelection());
        int column = 0;
        int line = 0;
        t.view.screenWindow()->getSelectionEnd(column, line);
        QCOMPARE(line, 5); // the last row that is shown, not one that is yet to come
        t.release(at);
    }

    void draggingBackToTheStart()
    {
        Fixture t(20, 5);
        t.feed("alpha beta");
        t.press(t.gap(3, 0));
        t.move(t.gap(7, 0));
        QCOMPARE(t.selected(), QStringLiteral("ha b"));
        t.move(t.gap(3, 0));
        QCOMPARE(t.selected(), QString());
        t.move(t.gap(1, 0));
        QCOMPARE(t.selected(), QStringLiteral("lp"));
    }

    void shiftClickExtends()
    {
        Fixture t(20, 12);
        t.feedLines(1, 100);
        // From a click, and past what the window shows.
        t.click(t.gap(0, t.row(QStringLiteral("line95"))));
        QCOMPARE(t.selected(), QString());
        t.click(t.gap(6, t.row(QStringLiteral("line98"))), Qt::ShiftModifier);
        QCOMPARE(t.selected(), lines(95, 98));
        t.click(t.gap(6, t.row(QStringLiteral("line96"))), Qt::ShiftModifier);
        QCOMPARE(t.selected(), lines(95, 96));
        t.click(t.gap(6, t.row(QStringLiteral("line99"))));
        t.view.screenWindow()->scrollTo(20);
        t.view.updateImage();
        t.click(t.gap(0, t.row(QStringLiteral("line22"))), Qt::ShiftModifier);
        QCOMPARE(t.selected(), lines(22, 99));

        // From a word, which stays selected as a whole on both sides.
        t.doubleClick(t.cell(2, t.row(QStringLiteral("line25"))));
        t.release(t.cell(2, 0));
        QTest::qWait(QApplication::doubleClickInterval() + 50); // not a triple click
        t.view.screenWindow()->scrollTo(60);
        t.view.updateImage();
        t.click(t.cell(1, t.row(QStringLiteral("line70"))), Qt::ShiftModifier);
        QCOMPARE(t.selected(), lines(25, 70));
        t.view.screenWindow()->scrollTo(5);
        t.view.updateImage();
        t.click(t.cell(3, t.row(QStringLiteral("line8"))), Qt::ShiftModifier);
        QCOMPARE(t.selected(), lines(8, 25));
    }

    // In a program that uses the mouse, Shift starts a selection.
    void shiftDragInAMouseProgram()
    {
        Fixture t(20, 12);
        t.feedLines(1, 5);
        t.click(t.gap(0, t.row(QStringLiteral("line1"))));
        t.feed("\x1b[?1000h");
        const int row = t.row(QStringLiteral("line3"));
        QCOMPARE(t.drag(t.gap(0, row), t.gap(4, row), Qt::ShiftModifier), QStringLiteral("line"));
        QCOMPARE(t.drag(t.gap(2, row), t.gap(5, row), Qt::ShiftModifier), QStringLiteral("ne3"));
        // Every other click is for the program, also one on the selection.
        QSignalSpy clicks(&t.view, &TerminalDisplay::mouseSignal);
        t.click(t.cell(3, row));
        t.click(t.cell(3, row), Qt::ControlModifier);
        QCOMPARE(clicks.size(), 4);
    }

    void holdingBeyondTheEdgeScrolls()
    {
        Fixture t(20, 10);
        t.feedLines(1, 200);
        t.press(t.gap(7, t.row(QStringLiteral("line195"))));
        t.move(QPoint(t.gap(0, 0).x(), -5));
        QTRY_VERIFY(t.view.screenWindow()->currentLine() < 180);
        QVERIFY2(t.selected().endsWith(lines(185, 195)), qPrintable(t.selected()));
        // Faster further away.
        const auto linesIn = [&t](int y) {
            t.move(QPoint(t.gap(0, 0).x(), y));
            const int before = t.view.screenWindow()->currentLine();
            QTest::qWait(400);
            return before - t.view.screenWindow()->currentLine();
        };
        const int near = linesIn(-2);
        const int far = linesIn(-5 * t.cellHeight);
        QVERIFY2(near > 0 && far > 2 * near, qPrintable(QStringLiteral("%1 %2").arg(near).arg(far)));
        // Back inside it stops, and the other way it goes down again.
        QCOMPARE(linesIn(t.gap(0, 5).y()), 0);
        QVERIFY(linesIn(t.view.height() + 20) < 0);
        t.release(QPoint(0, int(t.view.height()) + 20));
        const int line = t.view.screenWindow()->currentLine();
        QTest::qWait(300);
        QCOMPARE(t.view.screenWindow()->currentLine(), line);
    }

    // Something else can take the mouse, so that no release arrives.
    void scrollingStopsWithoutARelease()
    {
        const QList<std::function<void(Fixture &)>> ends{
            [](Fixture &t) {
                t.view.mouseUngrabEvent();
            },
            [](Fixture &t) {
                t.view.setVisible(false);
            },
            [](Fixture &t) {
                t.feed("\x1b[?1049h");
            },
        };
        for (const auto &end : ends) {
            Fixture t(20, 10);
            t.feedLines(1, 2000);
            t.press(t.gap(2, 5));
            t.move(QPoint(10, -5));
            QTest::qWait(200);
            end(t);
            t.feed("\x1b[?1049l");
            const int line = t.view.screenWindow()->currentLine();
            QTest::qWait(300);
            QCOMPARE(t.view.screenWindow()->currentLine(), line);
        }
    }

    // Dragging inside a selection selects; with Ctrl it drags the text out.
    void dragOnTheSelection()
    {
        Fixture t(40, 5);
        t.feed("rm -rf build\r\nother");
        t.tripleClick(t.cell(4, 0));
        t.release(t.cell(4, 0));
        QCOMPARE(t.selected(), QStringLiteral("rm -rf build\n"));
        QTest::qWait(QApplication::doubleClickInterval() + 50);

        QCOMPARE(t.drag(t.gap(7, 0), t.gap(12, 0)), QStringLiteral("build"));
        QVERIFY(t.view.findChildren<QDrag *>().isEmpty());

        t.press(t.cell(8, 0), Qt::ControlModifier);
        t.move(t.gap(30, 1), Qt::ControlModifier);
        const auto drags = t.view.findChildren<QDrag *>();
        QCOMPARE(drags.size(), 1);
        QCOMPARE(drags.first()->mimeData()->text(), QStringLiteral("build"));
        t.release(t.gap(30, 1), Qt::ControlModifier);

        // The next one selects again.
        QCOMPARE(t.drag(t.gap(0, 1), t.gap(5, 1)), QStringLiteral("other"));
    }

    // The view tells when there is a selection, also when output removes it.
    void copyAvailableFollowsTheSelection()
    {
        Fixture t(20, 5);
        t.feed("alpha beta");
        QSignalSpy available(&t.view, &TerminalDisplay::copyAvailable);
        t.drag(t.gap(0, 0), t.gap(5, 0));
        QCOMPARE(available.size(), 1);
        QCOMPARE(available.takeFirst().at(0).toBool(), true);
        t.feed("\r\nmore");
        QCOMPARE(available.size(), 0);
        t.feed("\x1b[H\x1b[J");
        QCOMPARE(available.size(), 1);
        QCOMPARE(available.takeFirst().at(0).toBool(), false);
    }
};

QTEST_MAIN(TestSelection)
#include "tst_selection.moc"

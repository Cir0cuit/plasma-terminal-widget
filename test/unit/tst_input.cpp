// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the TerminalView of the finished module sends to the program for keys,
// mouse buttons, the wheel, focus and input methods, and what it keeps for
// itself. A program in the terminal writes what it receives into a file.

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QInputMethod>
#include <QInputMethodQueryEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QtTest>

namespace
{
constexpr auto Source = R"(
    import QtQuick
    import io.github.cir0cuit.plasmaterminal.core as PT

    PT.TerminalView {
        width: 600
        height: 200
        padding: 4
        font.family: "monospace"
        font.pointSize: 9
        focus: true
        property alias shell: shellSession
        session: PT.TerminalSession {
            id: shellSession
            shellProgram: "/bin/sh"
        }
    }
)";

constexpr Qt::KeyboardModifiers CtrlShift = Qt::ControlModifier | Qt::ShiftModifier;

class TestInput : public QObject
{
    Q_OBJECT

private:
    QQmlEngine engine;
    QTemporaryDir directory;
    std::unique_ptr<QQuickWindow> window;
    QQuickItem *view = nullptr;
    qsizetype taken = 0; // how much of what the program has received was returned by take()

    QString file(const QString &name) const
    {
        return directory.filePath(name);
    }

    // Shows this output in the terminal, which is ready when it returns. The
    // program shows what is written into the file "more" as well.
    void start(const QByteArray &output)
    {
        window.reset();
        taken = 0;
        QFile::remove(file(QStringLiteral("received")));
        for (const auto &[name, content] : {std::pair{QStringLiteral("output"), output}, std::pair{QStringLiteral("more"), QByteArray()}}) {
            QFile text(file(name));
            QVERIFY(text.open(QIODevice::WriteOnly));
            text.write(content);
        }

        QQmlComponent component(&engine);
        component.setData(Source, QUrl());
        window = std::make_unique<QQuickWindow>();
        window->resize(600, 200);
        view = qobject_cast<QQuickItem *>(component.create());
        QVERIFY2(view, qPrintable(component.errorString()));
        view->setParent(window.get());
        view->setParentItem(window->contentItem());
        window->show();
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window.get()));

        auto *shell = view->property("shell").value<QObject *>();
        shell->setProperty("initialWorkingDirectory", directory.path());
        shell->setProperty("shellProgramArgs",
                           QStringList{QStringLiteral("-c"), QStringLiteral("stty raw -echo; cat output; tail -s 0.05 -n +1 -f more & exec cat > received")});
        QVERIFY(QMetaObject::invokeMethod(shell, "start"));
        QTRY_VERIFY(QFile::exists(file(QStringLiteral("received"))));
        QTest::qWait(100);
    }

    void show(const QByteArray &output)
    {
        QFile more(file(QStringLiteral("more")));
        QVERIFY(more.open(QIODevice::Append));
        more.write(output);
        more.close();
        QTest::qWait(400);
    }

    // What the program has received since the last time.
    QByteArray take()
    {
        QByteArray all;
        for (int i = 0; i < 100; ++i) {
            QTest::qWait(20);
            QFile received(file(QStringLiteral("received")));
            if (received.open(QIODevice::ReadOnly)) {
                const QByteArray now = received.readAll();
                if (now == all && (now.size() > taken || i > 10)) {
                    break;
                }
                all = now;
            }
        }
        const QByteArray result = all.mid(taken);
        taken = all.size();
        return result;
    }

    QPoint cell(double column, int line) const
    {
        const double width = QFontMetricsF(view->property("font").value<QFont>()).horizontalAdvance(QLatin1Char('x'));
        const int height = view->property("fontMetrics").toSize().height();
        return QPoint(4 + int((column + 0.2) * width), 4 + int((line + 0.5) * height));
    }
    void press(Qt::MouseButton button, QPoint position, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mousePress(window.get(), button, modifiers, position);
    }
    void move(QPoint position, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mouseEvent(QTest::MouseMove, window.get(), Qt::NoButton, modifiers, position);
    }
    void release(Qt::MouseButton button, QPoint position, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mouseRelease(window.get(), button, modifiers, position);
    }
    void wheel(QPoint angle, int times = 1, Qt::KeyboardModifiers modifiers = {})
    {
        const QPoint position = cell(2, 1);
        for (int i = 0; i < times; ++i) {
            QWheelEvent event(position, window->mapToGlobal(position), QPoint(), angle, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window.get(), &event);
        }
    }
    void wheel(int angle, int times = 1)
    {
        wheel(QPoint(0, angle), times);
    }
    // A key with its place on the keyboard, which QTest cannot send.
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers, const QString &text = {}, quint32 scanCode = 0)
    {
        for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, key, modifiers, scanCode, 0, 0, text);
            QCoreApplication::sendEvent(window.get(), &event);
        }
    }

    QString selected() const
    {
        QString text;
        QMetaObject::invokeMethod(view, "selectedText", Q_RETURN_ARG(QString, text));
        return text;
    }
    int scrollLine() const
    {
        int line = -1;
        QMetaObject::invokeMethod(view, "currentScrollLine", Q_RETURN_ARG(int, line));
        return line;
    }
    static QString clipboard()
    {
        return QGuiApplication::clipboard()->text();
    }

private Q_SLOTS:
    void initTestCase()
    {
        engine.addImportPath(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../../qml")));
        QVERIFY(directory.isValid());
    }

    void cleanupTestCase()
    {
        window.reset();
    }

    // Arrow keys would bring back earlier commands.
    void wheelAtAPrompt()
    {
        start("$ ");
        wheel(120);
        wheel(-120, 2);
        QCOMPARE(take(), QByteArray());
        show("\x1b[?1049h");
        wheel(120);
        QCOMPARE(take(), QByteArray("\x1b[A\x1b[A\x1b[A"));
        show("\x1b[?1049l");
        wheel(120);
        QCOMPARE(take(), QByteArray());
        show(QByteArray("line\r\n").repeated(100));
        const int bottom = scrollLine();
        QVERIFY(bottom > 50);
        wheel(120);
        QCOMPARE(scrollLine(), bottom - 3);
        QCOMPARE(take(), QByteArray());
    }

    void wheelInAPager()
    {
        start("\x1b[?1049h\x1b[?1h");
        wheel(-120);
        QCOMPARE(take(), QByteArray("\x1bOB").repeated(3));
        // Three notches, however finely the device slices them.
        for (const int step : {15, 24, 36, 40, 120}) {
            wheel(step, 360 / step);
            QCOMPARE(take(), QByteArray("\x1bOA").repeated(9));
        }
        // What is left of a movement does not count for the other direction.
        wheel(30);
        wheel(-30);
        QCOMPARE(take(), QByteArray());
        wheel(-10);
        QCOMPARE(take(), QByteArray("\x1bOB"));
        // A finger that moves sideways is never quite level.
        wheel(QPoint(60, 20), 10);
        QCOMPARE(take(), QByteArray());
    }

    void wheelInAMouseProgram()
    {
        start("\x1b[?1000h\x1b[?1006h");
        wheel(15, 7);
        QCOMPARE(take(), QByteArray());
        wheel(15);
        QCOMPARE(take(), QByteArray("\x1b[<64;3;2M"));
        wheel(-120);
        QCOMPARE(take(), QByteArray("\x1b[<65;3;2M"));
        wheel(-240);
        QCOMPARE(take(), QByteArray("\x1b[<65;3;2M").repeated(2));
    }

    void buttonsInAMouseProgram()
    {
        start("alpha beta\x1b[?1000h\x1b[?1006h");
        view->setProperty("middleClickPaste", true);
        QGuiApplication::clipboard()->setText(QStringLiteral("clip"));
        QSignalSpy menu(view, SIGNAL(contextMenuRequested(QPointF)));

        QTest::mouseClick(window.get(), Qt::RightButton, {}, cell(3, 1));
        QCOMPARE(take(), QByteArray("\x1b[<2;4;2M\x1b[<2;4;2m"));
        QTest::mouseClick(window.get(), Qt::MiddleButton, {}, cell(3, 1));
        QCOMPARE(take(), QByteArray("\x1b[<1;4;2M\x1b[<1;4;2m"));
        QCOMPARE(menu.size(), 0);

        // With Shift the widget keeps them.
        QTest::mouseClick(window.get(), Qt::RightButton, Qt::ShiftModifier, cell(3, 1));
        QCOMPARE(menu.size(), 1);
        QTest::mouseClick(window.get(), Qt::MiddleButton, Qt::ShiftModifier, cell(3, 1));
        QVERIFY(!take().contains("\x1b[<"));

        // Also a click on text that was selected with Shift.
        press(Qt::LeftButton, cell(0, 0), Qt::ShiftModifier);
        move(cell(5, 0), Qt::ShiftModifier);
        release(Qt::LeftButton, cell(5, 0), Qt::ShiftModifier);
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(2, 0));
        QCOMPARE(take(), QByteArray("\x1b[<0;3;1M\x1b[<0;3;1m"));

        show("\x1b[?1000l");
        QTest::mouseClick(window.get(), Qt::RightButton, {}, cell(3, 1));
        QCOMPARE(menu.size(), 2);
        QCOMPARE(take(), QByteArray());
    }

    void doubleClickInAMouseProgram()
    {
        start("alpha beta\x1b[?1000h\x1b[?1006h");
        for (const auto &[button, number] : {std::pair{Qt::LeftButton, "0"}, std::pair{Qt::RightButton, "2"}}) {
            QTest::mouseDClick(window.get(), button, {}, cell(3, 1));
            const QByteArray click = QByteArray("\x1b[<") + number + ";4;2M\x1b[<" + number + ";4;2m";
            QCOMPARE(take(), click + click);
        }

        // A click soon after a word was selected with Shift.
        QTest::mouseDClick(window.get(), Qt::LeftButton, Qt::ShiftModifier, cell(2, 0));
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(2, 0));
        QCOMPARE(take(), QByteArray("\x1b[<0;3;1M\x1b[<0;3;1m"));
    }

    // Whoever got the press gets the rest, whatever Shift does meanwhile.
    void releaseFollowsItsPress()
    {
        start("alpha beta\x1b[?1002h\x1b[?1006h");
        press(Qt::LeftButton, cell(0, 0));
        move(cell(2, 0), Qt::ShiftModifier);
        release(Qt::LeftButton, cell(2, 0), Qt::ShiftModifier);
        QCOMPARE(take(), QByteArray("\x1b[<0;1;1M\x1b[<32;3;1M\x1b[<0;3;1m"));
        QCOMPARE(selected(), QString());

        press(Qt::LeftButton, cell(0, 0), Qt::ShiftModifier);
        move(cell(2, 0), Qt::ShiftModifier);
        move(cell(5, 0));
        release(Qt::LeftButton, cell(5, 0));
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QCOMPARE(take(), QByteArray());

        // The program that got the press has ended.
        press(Qt::RightButton, cell(1, 1));
        QCOMPARE(take(), QByteArray("\x1b[<2;2;2M"));
        show("\x1b[?1002l");
        release(Qt::RightButton, cell(1, 1));
        QCOMPARE(take(), QByteArray());

        // Another one started while a button was held.
        press(Qt::LeftButton, cell(0, 0));
        move(cell(2, 0));
        show("\x1b[?1002h");
        move(cell(4, 0));
        release(Qt::LeftButton, cell(4, 0));
        QCOMPARE(take(), QByteArray());

        // The program knows nothing of the scrollback.
        show(QByteArray("line\r\n").repeated(100));
        QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, 0));
        QTest::mouseClick(window.get(), Qt::RightButton, {}, cell(1, 1));
        QCOMPARE(take(), QByteArray());
    }

    void movementInAMouseProgram()
    {
        // Mode 1000 is about buttons only; more presses would be more clicks.
        start("\x1b[?1000h\x1b[?1006h");
        press(Qt::RightButton, cell(1, 1));
        move(cell(4, 1));
        release(Qt::RightButton, cell(4, 1));
        QCOMPARE(take(), QByteArray("\x1b[<2;2;2M\x1b[<2;5;2m"));

        // Mode 1002 reports each new cell.
        show("\x1b[?1002h");
        press(Qt::RightButton, cell(1, 1));
        move(cell(1.4, 1));
        move(cell(4, 1));
        move(cell(4.4, 1));
        release(Qt::RightButton, cell(4.4, 1));
        QCOMPARE(take(), QByteArray("\x1b[<2;2;2M\x1b[<34;5;2M\x1b[<2;5;2m"));
    }

    void readOnlyMouse()
    {
        start("alpha beta\x1b[?1002h\x1b[?1006h");
        view->setProperty("readOnly", true);
        QSignalSpy menu(view, SIGNAL(contextMenuRequested(QPointF)));
        press(Qt::LeftButton, cell(0, 0));
        move(cell(3, 0));
        move(cell(5, 0));
        release(Qt::LeftButton, cell(5, 0));
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(7, 0));
        QCOMPARE(selected(), QStringLiteral("beta"));
        QTest::mouseClick(window.get(), Qt::RightButton, {}, cell(2, 1));
        QCOMPARE(menu.size(), 1);
        QTest::mouseClick(window.get(), Qt::MiddleButton, {}, cell(2, 1));
        wheel(120, 3);
        show("\x1b[?1002l\x1b[?1049h");
        wheel(120, 3);
        QCOMPARE(take(), QByteArray());

        // Not even the release of a button that is held meanwhile.
        view->setProperty("readOnly", false);
        show("\x1b[?1049l\x1b[?1002h");
        press(Qt::RightButton, cell(1, 1));
        QCOMPARE(take(), QByteArray("\x1b[<2;2;2M"));
        view->setProperty("readOnly", true);
        release(Qt::RightButton, cell(1, 1));
        QCOMPARE(take(), QByteArray());

        show(QByteArray("line\r\n").repeated(100));
        const int bottom = scrollLine();
        wheel(120);
        QCOMPARE(scrollLine(), bottom - 3);
        QCOMPARE(take(), QByteArray());
    }

    void readOnlyKeys()
    {
        start(QByteArray("line\r\n").repeated(100) + "alpha beta");
        view->setProperty("readOnly", true);
        QSignalSpy zoom(view, SIGNAL(zoomRequested(int)));
        QSignalSpy reset(view, SIGNAL(zoomResetRequested()));
        const int bottom = scrollLine();
        const int page = view->property("lines").toInt();

        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(2, page - 1));
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        key(Qt::Key_C, CtrlShift, QStringLiteral("\u0003"));
        QCOMPARE(clipboard(), QStringLiteral("alpha"));
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        key(Qt::Key_Insert, Qt::ControlModifier);
        QCOMPARE(clipboard(), QStringLiteral("alpha"));
        key(Qt::Key_Plus, CtrlShift, QStringLiteral("+"));
        key(Qt::Key_Underscore, CtrlShift, QStringLiteral("_"));
        QCOMPARE(zoom.size(), 2);
        key(Qt::Key_ParenRight, CtrlShift, QStringLiteral(")"));
        QCOMPARE(reset.size(), 1);

        key(Qt::Key_PageUp, Qt::ShiftModifier);
        QVERIFY(scrollLine() < bottom && scrollLine() >= bottom - page);
        key(Qt::Key_PageDown, Qt::ShiftModifier);
        QCOMPARE(scrollLine(), bottom);
        key(Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(scrollLine(), bottom - 1);
        key(Qt::Key_Down, Qt::ShiftModifier);
        QCOMPARE(scrollLine(), bottom);
        key(Qt::Key_Home, Qt::ShiftModifier);
        QCOMPARE(scrollLine(), 0);
        key(Qt::Key_End, Qt::ShiftModifier);
        QCOMPARE(scrollLine(), bottom);

        // Nothing else has an effect, whatever the shortcuts are set to.
        for (const bool shortcuts : {true, false}) {
            view->setProperty("builtInShortcuts", shortcuts);
            key(Qt::Key_V, CtrlShift, QStringLiteral("\u0016"));
            key(Qt::Key_Insert, Qt::ShiftModifier);
            key(Qt::Key_C, CtrlShift, QStringLiteral("\u0003"));
            key(Qt::Key_A, {}, QStringLiteral("a"));
            key(Qt::Key_PageUp, {});
            show("\x1b[?1049h");
            key(Qt::Key_PageUp, Qt::ShiftModifier);
            show("\x1b[?1049l");
            QInputMethodEvent commit;
            commit.setCommitString(QStringLiteral("b"));
            QCoreApplication::sendEvent(view, &commit);
        }
        QCOMPARE(take(), QByteArray());
    }

    void insertKey()
    {
        start("alpha beta");
        QGuiApplication::clipboard()->setText(QStringLiteral("clip"));
        key(Qt::Key_Insert, Qt::ShiftModifier);
        QCOMPARE(take(), QByteArray("clip"));
        key(Qt::Key_Insert, Qt::ShiftModifier | Qt::KeypadModifier);
        QCOMPARE(take(), QByteArray("clip"));
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(2, 0));
        key(Qt::Key_Insert, Qt::ControlModifier);
        QCOMPARE(clipboard(), QStringLiteral("alpha"));
        QCOMPARE(take(), QByteArray());
        key(Qt::Key_Insert, {});
        QCOMPARE(take(), QByteArray("\x1b[2~"));

        view->setProperty("builtInShortcuts", false);
        key(Qt::Key_Insert, Qt::ShiftModifier);
        QCOMPARE(take(), QByteArray("\x1b[2;2~"));
    }

    void zoomKeysOnOtherKeyboards_data()
    {
        QTest::addColumn<Qt::Key>("symbol");
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("scanCode");
        QTest::addColumn<int>("zoom");
        QTest::addColumn<int>("resets");
        QTest::addColumn<QByteArray>("sent");
        QTest::newRow("US +") << Qt::Key_Plus << "+" << 21 << 1 << 0 << QByteArray();
        QTest::newRow("US 0") << Qt::Key_ParenRight << ")" << 19 << 0 << 1 << QByteArray();
        QTest::newRow("US -") << Qt::Key_Underscore << "_" << 20 << -1 << 0 << QByteArray();
        QTest::newRow("US ?") << Qt::Key_Question << "?" << 61 << 0 << 0 << QByteArray("?");
        QTest::newRow("US *") << Qt::Key_Asterisk << "*" << 17 << 0 << 0 << QByteArray("*");
        QTest::newRow("German +") << Qt::Key_Asterisk << "*" << 35 << 1 << 0 << QByteArray();
        QTest::newRow("Portuguese +") << Qt::Key_Asterisk << "*" << 20 << 1 << 0 << QByteArray();
        QTest::newRow("Swedish +") << Qt::Key_Question << "?" << 20 << 1 << 0 << QByteArray();
        QTest::newRow("German 0") << Qt::Key_Equal << "=" << 19 << 0 << 1 << QByteArray();
        QTest::newRow("no position") << Qt::Key_Equal << "=" << 0 << 1 << 0 << QByteArray();
    }

    void zoomKeysOnOtherKeyboards()
    {
        QFETCH(Qt::Key, symbol);
        QFETCH(QString, text);
        QFETCH(int, scanCode);
        QFETCH(int, zoom);
        QFETCH(int, resets);
        QFETCH(QByteArray, sent);
        start("");
        QSignalSpy zoomed(view, SIGNAL(zoomRequested(int)));
        QSignalSpy reset(view, SIGNAL(zoomResetRequested()));
        key(symbol, CtrlShift, text, scanCode);
        QCOMPARE(zoomed.size(), qAbs(zoom));
        if (zoom != 0) {
            QCOMPARE(zoomed.at(0).at(0).toInt(), zoom);
        }
        QCOMPARE(reset.size(), resets);
        QCOMPARE(take(), sent);
    }

    void focusReports()
    {
        start("\x1b[?1004h");
        view->setFocus(false);
        QCOMPARE(take(), QByteArray("\x1b[O"));
        view->setFocus(true);
        QCOMPARE(take(), QByteArray("\x1b[I"));
        show("\x1b[?1004l");
        view->setFocus(false);
        view->setFocus(true);
        QCOMPARE(take(), QByteArray());

        // A program that ended without switching it off.
        show("\x1b[?1004h\x1b" "c");
        view->setFocus(false);
        view->setFocus(true);
        QCOMPARE(take(), QByteArray());

        // Also when the whole window loses the focus.
        show("\x1b[?1004h");
        QWindow other;
        other.show();
        other.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QCOMPARE(take(), QByteArray("\x1b[O"));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window.get()));
        QCOMPARE(take(), QByteArray("\x1b[I"));

        // The widget can go away while it has the focus.
        view->setParentItem(nullptr);
        QCOMPARE(take(), QByteArray("\x1b[O"));
        window.reset();
    }

    // Underlined with a hand while Ctrl is held, and opened by a click with it.
    void links()
    {
        const QString address = QStringLiteral("https://kde.org/x");
        start("\x1b[?25lsee (https://kde.org/x). http://b.org\r\n");
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        QSignalSpy menu(view, SIGNAL(contextMenuRequested(QPointF)));
        const auto linkAt = [this](QPointF position) {
            QString result;
            QMetaObject::invokeMethod(view, "linkAt", Q_RETURN_ARG(QString, result), Q_ARG(QPointF, position));
            return result;
        };
        const auto picture = [this] {
            QTest::qWait(50);
            return window->grabWindow();
        };
        const auto isMarked = [this] {
            return view->cursor().shape() == Qt::PointingHandCursor;
        };

        // Not without Ctrl.
        move(cell(10, 0));
        const QImage plain = picture();
        QVERIFY(!isMarked());
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(10, 0));
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ShiftModifier, cell(10, 0));
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier | Qt::AltModifier, cell(10, 0));
        QTest::mouseClick(window.get(), Qt::RightButton, Qt::ControlModifier, cell(10, 0));
        QTest::mouseClick(window.get(), Qt::MiddleButton, Qt::ControlModifier, cell(10, 0));
        QMetaObject::invokeMethod(view, "clearSelection");
        QCOMPARE(opened.size(), 0);
        QCOMPARE(menu.size(), 1);
        QCOMPARE(linkAt(menu.at(0).at(0).toPointF()), address);

        // The key, with the pointer in place already.
        QTest::keyPress(window.get(), Qt::Key_Control);
        QVERIFY(isMarked());
        const QImage marked = picture();
        QVERIFY(marked != plain);
        // Under the whole address and nothing else
        const QRect cells(QPoint(cell(4.9, 0).x(), 4), QPoint(cell(21.7, 0).x(), cell(0, 1).y()));
        for (int y = 0; y < plain.height(); ++y) {
            for (int x = 0; x < plain.width(); ++x) {
                QVERIFY2(marked.pixel(x, y) == plain.pixel(x, y) || cells.contains(x, y), qPrintable(QStringLiteral("%1,%2").arg(x).arg(y)));
            }
        }
        QTest::keyRelease(window.get(), Qt::Key_Control, Qt::ControlModifier);
        QVERIFY(!isMarked());
        QCOMPARE(picture(), plain);

        // The pointer, with the key held.
        const std::pair<double, bool> columns[] = {{4, false}, {5, true}, {21, true}, {22, false}, {25, true}, {36, true}, {38, false}};
        for (const auto &[column, isLink] : columns) {
            move(cell(column, 0), Qt::ControlModifier);
            QCOMPARE(isMarked(), isLink);
            QCOMPARE(!linkAt(cell(column, 0)).isEmpty(), isLink);
        }
        for (const QPoint beside : {QPoint(cell(30, 0).x(), 1), QPoint(cell(30, 0).x(), cell(0, 1).y()), QPoint(598, cell(0, 0).y()), QPoint(cell(30, 0).x(), 199)}) {
            move(beside, Qt::ControlModifier);
            QVERIFY(!isMarked());
        }
        move(cell(10, 0), Qt::ControlModifier);
        QVERIFY(isMarked());
        key(Qt::Key_C, Qt::ControlModifier, QStringLiteral("\u0003"));
        QCOMPARE(take(), QByteArray("\x03"));
        QVERIFY(isMarked());
        // The link moves away from the pointer.
        show("\x1b[2J\x1b[H\r\n(https://kde.org/x)");
        QVERIFY(!isMarked());
        show("\x1b[H12345678 https://b.org/");
        QVERIFY(isMarked());
        view->setFocus(false);
        QVERIFY(!isMarked());
        view->setFocus(true);

        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(3, 1));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.takeFirst().at(0).toString(), address);
        QTest::mouseClick(window.get(), Qt::LeftButton, CtrlShift, cell(12, 0));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.takeFirst().at(0).toString(), QStringLiteral("https://b.org/"));
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(0, 1));
        QCOMPARE(opened.size(), 0);
        QVERIFY(selected().isEmpty());

        // Once, however often it is clicked in a row.
        QTest::mouseDClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(3, 1));
        QCOMPARE(opened.size(), 1);
        opened.clear();

        QMetaObject::invokeMethod(view, "copyText", Q_ARG(QString, address));
        QCOMPARE(clipboard(), address);
        QCOMPARE(take(), QByteArray());
    }

    void linkClickOrDrag()
    {
        start("https://kde.org/x https://b.org/ last\r\n");
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        const auto wait = [] {
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        };

        // A hand that shakes still clicks.
        press(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        move(cell(3, 0) + QPoint(6, 2), Qt::ControlModifier);
        release(Qt::LeftButton, cell(3, 0) + QPoint(6, 2), Qt::ControlModifier);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(selected(), QString());
        wait();

        // A drag selects, from where it began.
        press(Qt::LeftButton, cell(8, 0), Qt::ControlModifier);
        move(cell(12, 0), Qt::ControlModifier);
        move(cell(15, 0), Qt::ControlModifier);
        release(Qt::LeftButton, cell(15, 0), Qt::ControlModifier);
        QCOMPARE(selected(), QStringLiteral("kde.org"));
        wait();

        // On a selected link a click opens it, too.
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(10, 0));
        QCOMPARE(opened.size(), 2);
        QCOMPARE(selected(), QString());
        wait();

        // The link has gone or changed, or Ctrl has, before the release.
        press(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        release(Qt::LeftButton, cell(3, 0));
        press(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        show("\x1b[Hhttps://evil.org/y");
        release(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        press(Qt::LeftButton, cell(3, 0));
        release(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        press(Qt::LeftButton, cell(3, 1), Qt::ControlModifier);
        release(Qt::LeftButton, cell(3, 0), Qt::ControlModifier);
        QCOMPARE(opened.size(), 2);
    }

    // Such a program gets the click unless Shift is held.
    void linksInAMouseProgram()
    {
        start("https://kde.org/x\x1b[?1002h\x1b[?1006h");
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        move(cell(3, 0), Qt::ControlModifier);
        QCOMPARE(view->cursor().shape(), Qt::ArrowCursor);
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(3, 0));
        QCOMPARE(take(), QByteArray("\x1b[<0;4;1M\x1b[<0;4;1m"));
        QCOMPARE(opened.size(), 0);

        move(cell(4, 0), CtrlShift);
        QCOMPARE(view->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(window.get(), Qt::LeftButton, CtrlShift, cell(4, 0));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(take(), QByteArray());

        // The mouse changes hands while the pointer stays where it is.
        move(cell(5, 0), Qt::ControlModifier);
        QCOMPARE(view->cursor().shape(), Qt::ArrowCursor);
        show("\x1b[?1002l");
        QCOMPARE(view->cursor().shape(), Qt::PointingHandCursor);
        show("\x1b[?1002h");
        QCOMPARE(view->cursor().shape(), Qt::ArrowCursor);
        view->setProperty("readOnly", true);
        QCOMPARE(view->cursor().shape(), Qt::PointingHandCursor);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(3, 0));
        QCOMPARE(opened.size(), 2);
        QCOMPARE(take(), QByteArray());
    }

    // A widget package that does not know links gets the clicks as before.
    void linksWithoutAReceiver()
    {
        start("https://kde.org/x");
        move(cell(3, 0), Qt::ControlModifier);
        QCOMPARE(view->cursor().shape(), Qt::IBeamCursor);
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(3, 0));
        // It has an item behind the view that wants to know the pointer.
        QVERIFY(!view->acceptHoverEvents());
    }

    // Longer than the view, so that a part of it is always out of sight.
    void linkBeyondTheView()
    {
        start("");
        const int columns = view->property("columns").toInt();
        const QByteArray address = "https://kde.org/?code=" + QByteArray("0123456789").repeated(columns * 2);
        start("$ login\r\n" + address + "\r\n$ " + QByteArray("\r\n").repeated(3));
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        const int lines = view->property("lines").toInt();
        QVERIFY(address.size() > lines * view->property("columns").toInt());
        for (int top = 0; top <= scrollLine(); ++top) {
            QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, top));
            for (int line = 0; line < lines; ++line) {
                move(cell(1, line), Qt::ControlModifier);
                const bool isLink = view->cursor().shape() == Qt::PointingHandCursor;
                if (line > 0 && line < lines - 5) {
                    QVERIFY(isLink);
                }
                window->grabWindow();
                opened.clear();
                QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, cell(1, line));
                QCOMPARE(opened.size(), isLink ? 1 : 0);
                if (isLink) {
                    QCOMPARE(opened.at(0).at(0).toString().toLatin1(), address);
                }
            }
            QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, 1000));
        }
    }

    // No address is put together from old and new output.
    void linksInHeavyOutput()
    {
        start("");
        view->property("shell").value<QObject *>()->setProperty("scrollbackLines", 30);
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        const int columns = view->property("columns").toInt();
        const int lines = view->property("lines").toInt();
        QByteArray output;
        for (int i = 1000; i < 9000; ++i) {
            output += "https://kde.org/" + (QByteArray::number(i) + '-').repeated(columns * (lines + i % 3) / 5) + "end\r\n";
        }
        QFile more(file(QStringLiteral("more")));
        QVERIFY(more.open(QIODevice::Append));
        more.write(output);
        more.close();

        QElapsedTimer timer;
        timer.start();
        int marked = 0;
        for (int i = 0; timer.elapsed() < 1500; ++i) {
            const QPoint place = cell(1 + i % 7, i % lines);
            move(place, Qt::ControlModifier);
            marked += view->cursor().shape() == Qt::PointingHandCursor;
            QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ControlModifier, place);
            if (i % 10 == 0) {
                QMetaObject::invokeMethod(view, "scrollLines", Q_ARG(int, i % 20 ? 7 : -7));
            }
            QCoreApplication::processEvents();
        }
        QVERIFY(marked > 0);
        QVERIFY(opened.size() > 0);
        for (const auto &arguments : std::as_const(opened)) {
            const QString address = arguments.at(0).toString();
            const QString number = address.mid(16, 4);
            QString rest = address.mid(16);
            rest.remove(number + QLatin1Char('-'));
            // The last lines of an address may still have to come.
            QVERIFY2(rest == QLatin1String("end") || (number + QLatin1Char('-')).startsWith(rest) || QStringLiteral("end").startsWith(rest), qPrintable(address));
        }
    }

    // Sizes, fonts and output that change while a link is underlined.
    void linkWhileEverythingChanges()
    {
        start("x https://kde.org/a/b/c/d/e/f/g/h/i/j/k/l/m/n\r\n");
        QSignalSpy opened(view, SIGNAL(linkActivated(QString)));
        for (int i = 0; i < 6; ++i) {
            move(cell(3, 0), Qt::ControlModifier);
            view->setWidth(i % 2 ? 600 : 5 + 17 * i);
            window->grabWindow();
            view->setHeight(i % 3 ? 200 : 3 + 5 * i);
            view->setProperty("lineSpacing", i % 4);
            window->grabWindow();
            show(i % 5 ? "https://kde.org/\xe4\xb8\xad" : "\x1b[2J\x1b[H\x1b#6x https://kde.org/a\r\n");
            move(cell(3, 1), Qt::ControlModifier);
            window->grabWindow();
        }
        show("\x1b[2J\x1b[H\x1b#6https://kde.org/a\r\nhttps://kde.org/b");
        view->setSize(QSizeF(600, 200));
        // A line in double width shows other text at this place.
        move(cell(3, 0), Qt::ControlModifier);
        QCOMPARE(view->cursor().shape(), Qt::IBeamCursor);
        move(cell(3, 1), Qt::ControlModifier);
        QCOMPARE(view->cursor().shape(), Qt::PointingHandCursor);
        window.reset();
    }

    // Where an input method puts its list of candidates.
    void inputMethodKnowsTheCursor()
    {
        start("alpha");
        const QSize cells = view->property("fontMetrics").toSize();
        QInputMethodQueryEvent query(Qt::ImEnabled | Qt::ImHints | Qt::ImCursorRectangle | Qt::ImFont);
        QCoreApplication::sendEvent(view, &query);
        QCOMPARE(query.value(Qt::ImEnabled), QVariant(true));
        QVERIFY(query.value(Qt::ImHints).toInt() & Qt::ImhNoPredictiveText);
        QCOMPARE(query.value(Qt::ImFont).value<QFont>(), view->property("font").value<QFont>());
        const QRectF rectangle = query.value(Qt::ImCursorRectangle).toRectF();
        QVERIFY(rectangle.contains(cell(5.4, 0)));
        QVERIFY(rectangle.width() <= cells.width() + 1);

        QInputMethod *method = QGuiApplication::inputMethod();
        QCOMPARE(QGuiApplication::focusObject(), view);
        QTRY_VERIFY(method->cursorRectangle().contains(cell(5.4, 0)));
        QSignalSpy moved(method, &QInputMethod::cursorRectangleChanged);
        show("\r\n\x1b[?25lbe");
        QVERIFY(moved.size() > 0);
        QVERIFY(method->cursorRectangle().contains(cell(2.4, 1)));
        // Output that leaves the cursor where it is, is not reported.
        moved.clear();
        show("\x1b[1;1HX\x1b[2;3H");
        QCOMPARE(moved.size(), 0);
        view->setProperty("padding", 20);
        QVERIFY(moved.size() > 0);

        view->setProperty("readOnly", true);
        QInputMethodQueryEvent enabled(Qt::ImEnabled);
        QCoreApplication::sendEvent(view, &enabled);
        QCOMPARE(enabled.value(Qt::ImEnabled), QVariant(false));
    }

    // Text that is being composed looks as if it was typed already.
    void composedText()
    {
        start("\x1b[?25l" + QByteArray("x").repeated(60));
        view->setProperty("cursorShape", 2);
        const auto picture = [this](QRect area = {}) {
            QTest::qWait(50);
            const QImage image = window->grabWindow();
            return area.isNull() ? image : image.copy(area);
        };
        const auto compose = [this](const QString &text) {
            QInputMethodEvent event(text, {});
            QCoreApplication::sendEvent(view, &event);
        };
        // Without the first letter, which has the cursor.
        const QRect letters(cell(61, 0).x(), 4, 20, cell(0, 0).y() * 2 - 8);
        const QImage before = picture();
        compose(QStringLiteral("HHH"));
        const QImage composed = picture(letters);
        compose({});
        QCOMPARE(picture(), before);
        show("HHH");
        QCOMPARE(picture(letters), composed);
        QCOMPARE(take(), QByteArray());

        // Neither at the end of the row nor beyond ASCII is it out of sight.
        const int columns = view->property("columns").toInt();
        show("\r\n" + QByteArray("x").repeated(columns));
        const QImage full = picture();
        for (const QString &text : {QStringLiteral("e\u0301"), QStringLiteral("中文"), QStringLiteral("👍"), QString(500, QLatin1Char('H'))}) {
            compose(text);
            QVERIFY(picture() != full);
            compose({});
            QCOMPARE(picture(), full);
        }

        // It does not stay when the input method cannot remove it.
        compose(QStringLiteral("HHH"));
        QVERIFY(picture() != full);
        view->setProperty("readOnly", true);
        QCOMPARE(picture(), full);
        view->setProperty("readOnly", false);
        compose(QStringLiteral("HHH"));
        view->setFocus(false);
        view->setFocus(true);
        QCOMPARE(picture(), full);

        show(QByteArray("line\r\n").repeated(100));
        const int bottom = scrollLine();
        QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, 0));
        QCOMPARE(scrollLine(), 0);
        compose(QStringLiteral("HHH"));
        QCOMPARE(scrollLine(), bottom);
    }
};
}

QTEST_MAIN(TestInput)
#include "tst_input.moc"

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
                           QStringList{QStringLiteral("-c"), QStringLiteral("stty raw -echo; cat output; tail -n +1 -f more & exec cat > received")});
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
};
}

QTEST_MAIN(TestInput)
#include "tst_input.moc"

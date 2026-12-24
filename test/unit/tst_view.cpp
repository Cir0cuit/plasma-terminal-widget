// SPDX-License-Identifier: GPL-2.0-or-later
//
// The TerminalView of the finished module, in a window that is not shown on
// any screen: mouse, clipboard, paste and drop. A program in the terminal
// writes what it receives into a file.

#include <QClipboard>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QMimeData>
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

class TestView : public QObject
{
    Q_OBJECT

private:
    QQmlEngine engine;
    QTemporaryDir directory;
    std::unique_ptr<QQuickWindow> window;
    QQuickItem *view = nullptr;
    QByteArray before; // what the program has received before the last take()

    QString file(const QString &name) const
    {
        return directory.filePath(name);
    }

    // Shows this output in the terminal, which is ready when it returns.
    // Output of the command, if there is one, comes while the test goes on.
    void start(const QByteArray &output, int scrollback = 10000, const char *command = "; exec cat > received")
    {
        window.reset();
        before.clear();
        QFile::remove(file(QStringLiteral("received")));
        QFile text(file(QStringLiteral("output")));
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write(output);
        text.close();

        QQmlComponent component(&engine);
        component.setData(Source, QUrl());
        window = std::make_unique<QQuickWindow>();
        window->resize(600, 200);
        view = qobject_cast<QQuickItem *>(component.create());
        QVERIFY2(view, qPrintable(component.errorString()));
        view->setParent(window.get());
        view->setParentItem(window->contentItem());
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));

        auto *shell = view->property("shell").value<QObject *>();
        shell->setProperty("scrollbackLines", scrollback);
        shell->setProperty("initialWorkingDirectory", directory.path());
        shell->setProperty("shellProgramArgs", QStringList{QStringLiteral("-c"), QStringLiteral("stty raw -echo; cat output") + QLatin1String(command)});
        QVERIFY(QMetaObject::invokeMethod(shell, "start"));
        QTRY_VERIFY(QFile::exists(file(QStringLiteral("received"))));
        QTest::qWait(100);
    }

    // What the program has received since the last time.
    QByteArray take()
    {
        QFile received(file(QStringLiteral("received")));
        QByteArray all;
        for (int i = 0; i < 100; ++i) {
            QTest::qWait(20);
            received.close();
            if (received.open(QIODevice::ReadOnly)) {
                const QByteArray now = received.readAll();
                if (now == all && (now.size() > before.size() || i > 10)) {
                    break;
                }
                all = now;
            }
        }
        const QByteArray result = all.mid(before.size());
        before = all;
        return result;
    }

    QPoint cell(double column, int line) const
    {
        const QSize cells = view->property("fontMetrics").toSize();
        return QPoint(4 + int((column + 0.1) * cells.width()), 4 + int((line + 0.5) * cells.height()));
    }
    void drag(QPoint from, QPoint to, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mousePress(window.get(), Qt::LeftButton, modifiers, from);
        QTest::mouseEvent(QTest::MouseMove, window.get(), Qt::NoButton, modifiers, (from + to) / 2);
        QTest::mouseEvent(QTest::MouseMove, window.get(), Qt::NoButton, modifiers, to);
        QTest::mouseRelease(window.get(), Qt::LeftButton, modifiers, to);
    }
    QString selected() const
    {
        QString text;
        QMetaObject::invokeMethod(view, "selectedText", Q_RETURN_ARG(QString, text));
        return text;
    }
    static QString clipboard()
    {
        return QGuiApplication::clipboard()->text();
    }

    void paste(const QString &text)
    {
        QGuiApplication::clipboard()->setText(text);
        QMetaObject::invokeMethod(view, "paste");
    }
    void drop(QMimeData *data)
    {
        const std::unique_ptr<QMimeData> owner(data);
        QDropEvent event(QPointF(50, 50), Qt::CopyAction, data, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view, &event);
        QVERIFY(event.isAccepted());
    }
    static QMimeData *textData(const QString &text)
    {
        auto *data = new QMimeData;
        data->setText(text);
        return data;
    }
    static QMimeData *urlData(const QStringList &urls)
    {
        auto *data = new QMimeData;
        QList<QUrl> list;
        for (const QString &url : urls) {
            list << (url.startsWith(QLatin1Char('/')) ? QUrl::fromLocalFile(url) : QUrl(url));
        }
        data->setUrls(list);
        return data;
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

    // The way Qt Quick delivers the mouse: nothing must end a selection early.
    void selectWithTheMouse()
    {
        start("alpha beta gamma\r\nrm -rf build\r\nthird");
        drag(cell(0, 0), cell(10, 0));
        QCOMPARE(selected(), QStringLiteral("alpha beta"));
        QTest::mouseClick(window.get(), Qt::LeftButton, Qt::ShiftModifier, cell(5, 2));
        QCOMPARE(selected(), QStringLiteral("alpha beta gamma\nrm -rf build\nthird"));

        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(7, 0));
        QCOMPARE(selected(), QStringLiteral("beta"));
        QTest::mousePress(window.get(), Qt::LeftButton, {}, cell(7, 0));
        QCOMPARE(selected(), QStringLiteral("alpha beta gamma\n"));
        QTest::mouseMove(window.get(), cell(7, 1));
        QCOMPARE(selected(), QStringLiteral("alpha beta gamma\nrm -rf build\n"));
        QTest::mouseRelease(window.get(), Qt::LeftButton, {}, cell(7, 1));

        // Inside the selection, too.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        drag(cell(7, 1), cell(12, 1));
        QCOMPARE(selected(), QStringLiteral("build"));
    }

    // The view keeps the mouse when it leaves the window with the button held.
    void scrollWithTheMouseOutside()
    {
        start(QByteArray("line\r\n").repeated(300));
        const auto line = [this] {
            int result = -1;
            QMetaObject::invokeMethod(view, "currentScrollLine", Q_RETURN_ARG(int, result));
            return result;
        };
        const int bottom = line();
        QTest::mousePress(window.get(), Qt::LeftButton, {}, cell(2, 3));
        QTest::mouseMove(window.get(), cell(2, 1));
        QTest::mouseMove(window.get(), QPoint(20, -30));
        QTRY_VERIFY(line() < bottom - 20);
        QTest::mouseRelease(window.get(), Qt::LeftButton, {}, QPoint(20, -30));
        QVERIFY(selected().count(QLatin1Char('\n')) > 20);
        const int end = line();
        QTest::qWait(300);
        QCOMPARE(line(), end);
    }

    // 'hasSelection' is what enables Copy in the menu.
    void hasSelectionFollowsTheOutput()
    {
        start("alpha beta\x1b[?2004h");
        QSignalSpy spy(view, SIGNAL(selectionChangedNotify()));
        drag(cell(0, 0), cell(5, 0));
        QCOMPARE(spy.size(), 1);
        QVERIFY(view->property("hasSelection").toBool());
        QMetaObject::invokeMethod(view, "clearSelection");
        QCOMPARE(spy.size(), 2);
        QVERIFY(!view->property("hasSelection").toBool());
    }

    void copyOnSelect()
    {
        start("alpha beta\r\n\r\n\r\n");
        view->setProperty("copyOnSelect", true);
        const auto reset = [] {
            QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        };
        reset();
        drag(cell(0, 0), cell(5, 0));
        QCOMPARE(clipboard(), QStringLiteral("alpha"));
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(7, 0));
        QCOMPARE(clipboard(), QStringLiteral("beta"));
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(7, 0));
        QCOMPARE(clipboard(), QStringLiteral("alpha beta\n"));

        // Neither a click nor blanks replace what was copied elsewhere.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        reset();
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(2, 0));
        drag(cell(5, 1), cell(7, 1));
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(9, 1));
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(9, 1));
        QVERIFY(view->property("hasSelection").toBool());
        QCOMPARE(clipboard(), QStringLiteral("other"));
        // Unless Copy is chosen.
        QMetaObject::invokeMethod(view, "copy");
        QCOMPARE(clipboard(), QStringLiteral("\n"));
    }

    // A key pressed before the button is released does not prevent the copy.
    void copyOnSelectWithAKey_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<bool>("readOnly");
        QTest::newRow("Ctrl") << int(Qt::Key_Control) << false;
        QTest::newRow("Shift") << int(Qt::Key_Shift) << false;
        QTest::newRow("letter") << int(Qt::Key_A) << false;
        QTest::newRow("read-only") << int(Qt::Key_Control) << true;
    }
    void copyOnSelectWithAKey()
    {
        QFETCH(int, key);
        QFETCH(bool, readOnly);
        start("alpha beta");
        view->setProperty("copyOnSelect", true);
        view->setProperty("readOnly", readOnly);
        view->forceActiveFocus();
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));

        QTest::mousePress(window.get(), Qt::LeftButton, {}, cell(0, 0));
        QTest::mouseEvent(QTest::MouseMove, window.get(), Qt::NoButton, {}, cell(3, 0));
        QTest::mouseEvent(QTest::MouseMove, window.get(), Qt::NoButton, {}, cell(5, 0));
        QTest::keyClick(window.get(), Qt::Key(key));
        QCOMPARE(clipboard(), QStringLiteral("other"));
        QTest::mouseRelease(window.get(), Qt::LeftButton, {}, cell(5, 0));
        QCOMPARE(selected(), QStringLiteral("alpha"));
        QCOMPARE(clipboard(), QStringLiteral("alpha"));

        // Only once: the next click selects nothing.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        QTest::mousePress(window.get(), Qt::LeftButton, {}, cell(2, 0));
        QTest::keyClick(window.get(), Qt::Key(key));
        QTest::mouseRelease(window.get(), Qt::LeftButton, {}, cell(2, 0));
        QCOMPARE(clipboard(), QStringLiteral("other"));
    }

    // A click for the program does not copy the selection from before.
    void copyOnSelectInAMouseProgram()
    {
        start("alpha beta\x1b[?1000h");
        view->setProperty("copyOnSelect", true);
        drag(cell(0, 0), cell(5, 0), Qt::ShiftModifier);
        QCOMPARE(clipboard(), QStringLiteral("alpha"));
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, cell(8, 0));
        QVERIFY(view->property("hasSelection").toBool());
        QCOMPARE(clipboard(), QStringLiteral("other"));
    }

    // Hidden control characters in copied text must not act as keys.
    void pasteWithoutControlCharacters_data()
    {
        QTest::addColumn<bool>("bracketed");
        QTest::newRow("bracketed") << true;
        QTest::newRow("plain") << false;
    }

    void pasteWithoutControlCharacters()
    {
        QFETCH(bool, bracketed);
        start(bracketed ? "\x1b[?2004h" : "");
        const QByteArray open = bracketed ? "\x1b[200~" : "";
        const QByteArray close = bracketed ? "\x1b[201~" : "";
        paste(QStringLiteral("ls \u001b[201~\u0003\u0015\u007f\u009b1\ttab\r\ntwo\nthree\r\u001b\n"));
        QCOMPARE(take(), open + "ls [201~1\ttab\rtwo\rthree\r" + close);
        // Text in other scripts is left as it is.
        paste(QString::fromUtf8("żółć 中文 👍🏽 a\u00a0b\u200d"));
        QCOMPARE(take(), open + "żółć 中文 👍🏽 a\u00a0b\u200d" + close);
        paste(QStringLiteral("\u001b"));
        QCOMPARE(take(), QByteArray());
    }

    // Files copied in a file manager.
    void pasteFiles()
    {
        start("");
        const auto pasteUrls = [this](const QStringList &urls, const QString &text = QString()) {
            QMimeData *data = urlData(urls);
            if (!text.isNull()) {
                data->setText(text);
            }
            QGuiApplication::clipboard()->setMimeData(data);
            QMetaObject::invokeMethod(view, "paste");
        };
        pasteUrls({QStringLiteral("/tmp/a b"), QStringLiteral("/tmp/c;d")});
        QCOMPARE(take(), QByteArray("'/tmp/a b' '/tmp/c;d' "));
        // Text that comes with a web address stays text.
        pasteUrls({QStringLiteral("https://example.org/a?b=1")}, QStringLiteral("a link"));
        QCOMPARE(take(), QByteArray("a link"));
        pasteUrls({QStringLiteral("/tmp/a"), QStringLiteral("https://example.org/")}, QStringLiteral("both"));
        QCOMPARE(take(), QByteArray("both"));
    }

    void dropFiles()
    {
        start("");
        const QList<std::pair<QString, QByteArray>> paths{
            {QStringLiteral("/tmp/plain-1.2_x+y@z,a=b:c%d"), "/tmp/plain-1.2_x+y@z,a=b:c%d "},
            {QStringLiteral("/tmp/żółć/中文"), "/tmp/żółć/中文 "},
            {QStringLiteral("/tmp/Wow!.mp3"), "'/tmp/Wow!.mp3' "},
            {QStringLiteral("/tmp/x{1,2}y"), "'/tmp/x{1,2}y' "},
            {QStringLiteral("/tmp/it's $HOME"), "'/tmp/it'\\''s $HOME' "},
            {QStringLiteral("/tmp/^caret"), "'/tmp/^caret' "},
            {QStringLiteral("/tmp/esc\u001bape"), "'/tmp/escape' "},
        };
        for (const auto &[path, sent] : paths) {
            drop(urlData({path}));
            QCOMPARE(take(), sent);
        }
        // Several drops in a row stay apart.
        drop(urlData({QStringLiteral("/tmp/a"), QStringLiteral("/tmp/b")}));
        drop(urlData({QStringLiteral("https://example.org/a?b=1&c")}));
        QCOMPARE(take(), QByteArray("/tmp/a /tmp/b 'https://example.org/a?b=1&c' "));
    }

    // Dropped text is a paste: the shell does not run it at once.
    void dropText()
    {
        start("\x1b[?2004h");
        QSignalSpy spy(view, SIGNAL(textDropped(QString)));
        view->setFocus(false);
        drop(textData(QStringLiteral("echo one\necho \u001b[201~two\n")));
        QCOMPARE(take(), QByteArray("\x1b[200~echo one\recho [201~two\r\x1b[201~"));
        QVERIFY(view->hasFocus());
        // The widget of an earlier version would send it a second time.
        QCOMPARE(spy.size(), 0);
    }

    void confirmMultilinePaste()
    {
        start("");
        QCOMPARE(view->property("confirmMultilinePaste"), QVariant(false));
        QSignalSpy asked(view, SIGNAL(multilinePasteRequested(QString)));
        QSignalSpy changed(view, SIGNAL(confirmMultilinePasteChanged()));
        paste(QStringLiteral("one\ntwo"));
        QCOMPARE(take(), QByteArray("one\rtwo"));
        QCOMPARE(asked.size(), 0);

        view->setProperty("confirmMultilinePaste", true);
        QCOMPARE(changed.size(), 1);
        paste(QStringLiteral("one line"));
        QCOMPARE(take(), QByteArray("one line"));
        QCOMPARE(asked.size(), 0);
        paste(QStringLiteral("one\r\n\u001btwo\n"));
        drop(textData(QStringLiteral("three\n")));
        QCOMPARE(take(), QByteArray());
        QCOMPARE(asked.size(), 2);
        const QString text = asked.at(0).at(0).toString();
        QCOMPARE(text, QStringLiteral("one\r\ntwo\n"));
        QCOMPARE(asked.at(1).at(0).toString(), QStringLiteral("three\n"));
        QVERIFY(QMetaObject::invokeMethod(view, "pasteText", Q_ARG(QString, text)));
        QCOMPARE(take(), QByteArray("one\rtwo\r"));
        QCOMPARE(asked.size(), 2);

        view->setProperty("readOnly", true);
        QVERIFY(QMetaObject::invokeMethod(view, "pasteText", Q_ARG(QString, text)));
        paste(text);
        QCOMPARE(take(), QByteArray());
        QCOMPARE(asked.size(), 2);
    }

    // The program knows a paste from typing, so there is nothing to ask.
    void noQuestionWithBracketedPaste()
    {
        start("\x1b[?2004h");
        view->setProperty("confirmMultilinePaste", true);
        QSignalSpy asked(view, SIGNAL(multilinePasteRequested(QString)));
        paste(QStringLiteral("one\ntwo\n"));
        QCOMPARE(take(), QByteArray("\x1b[200~one\rtwo\r\x1b[201~"));
        QCOMPARE(asked.size(), 0);
    }

    void findSelectsAndScrolls()
    {
        QByteArray output("needle top\r\n");
        output += QByteArray("line\r\n").repeated(300) + "Needle middle needle\r\n" + QByteArray("line\r\n").repeated(300) + "last needle";
        start(output);
        QGuiApplication::clipboard()->setText(QStringLiteral("other"));
        view->setProperty("copyOnSelect", true);
        const auto line = [this] {
            int result = -1;
            QMetaObject::invokeMethod(view, "currentScrollLine", Q_RETURN_ARG(int, result));
            return result;
        };
        const int lines = view->property("lines").toInt();
        const int bottom = 602 - lines + 1;
        const qreal covered = 4 + 2 * view->property("fontMetrics").toSize().height(); // two lines
        QSignalSpy finished(view, SIGNAL(findFinished(bool, bool)));
        const auto find = [&](const char *text, int direction, bool matchCase = false) {
            finished.clear();
            QMetaObject::invokeMethod(view,
                                      "find",
                                      Q_ARG(QString, QString::fromUtf8(text)),
                                      Q_ARG(int, direction),
                                      Q_ARG(bool, matchCase),
                                      Q_ARG(qreal, covered));
            if (finished.isEmpty()) {
                finished.wait();
            }
            return finished.value(0);
        };
        const QVariantList found{true, false};
        const QVariantList foundCovered{true, true};
        const QVariantList missing{false, false};

        // What can be seen does not move.
        QCOMPARE(line(), bottom);
        QCOMPARE(find("needle", 0), found);
        QCOMPARE(selected(), QStringLiteral("needle"));
        QCOMPARE(line(), bottom);
        // Otherwise it comes to the middle of the part that is not covered.
        QCOMPARE(find("needle", -1), found);
        QCOMPARE(line(), 301 - 2 - (lines - 2) / 2);
        QCOMPARE(find("needle", -1), found);
        QCOMPARE(selected(), QStringLiteral("Needle"));
        QCOMPARE(find("needle", -1), foundCovered);
        QCOMPARE(line(), 0);
        QCOMPARE(find("needle", -1), found);
        QCOMPARE(line(), bottom);
        QCOMPARE(find("Needle", 1, true), found);
        QCOMPARE(selected(), QStringLiteral("Needle"));
        // Under what covers the view is not in view.
        QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, 300));
        QCOMPARE(find("middle", 1), found);
        QCOMPARE(line(), 301 - 2 - (lines - 2) / 2);

        QCOMPARE(find("nothing", 0), missing);
        QVERIFY(!view->property("hasSelection").toBool());
        QCOMPARE(line(), 301 - 2 - (lines - 2) / 2);
        QCOMPARE(find("middle", 0), found);
        QCOMPARE(find("", 0), QVariantList());
        QVERIFY(!view->property("hasSelection").toBool());
        QCOMPARE(clipboard(), QStringLiteral("other"));
        QCOMPARE(take(), QByteArray());
    }

    // The match stays where it is while output drops lines at the other end.
    void findDuringOutput()
    {
        start(QByteArray("line\r\n").repeated(60000) + "needle\r\n" + QByteArray("line\r\n").repeated(10000), 60000, "; touch received; for i in $(seq 200); do yes line | head -n 200; sleep 0.005; done");
        QSignalSpy finished(view, SIGNAL(findFinished(bool, bool)));
        const int lines = view->property("lines").toInt();
        for (int i = 0; i < 8; ++i) {
            finished.clear();
            QMetaObject::invokeMethod(view, "clearSelection");
            QMetaObject::invokeMethod(view, "scrollToLine", Q_ARG(int, 0));
            QMetaObject::invokeMethod(view, "find", Q_ARG(QString, QStringLiteral("needle")), Q_ARG(int, -1), Q_ARG(bool, false));
            QTRY_COMPARE(finished.size(), 1);
            QTest::qWait(60);
            const QImage image = window->grabWindow();
            const auto background = [&](int column, int line) {
                return image.pixelColor(cell(column, line) - QPoint(0, view->property("fontMetrics").toSize().height() / 2 - 1));
            };
            QVERIFY(background(1, lines / 2) != background(10, lines / 2));
            QCOMPARE(background(1, lines / 2 - 1), background(10, lines / 2 - 1));
            QCOMPARE(background(1, lines / 2 + 1), background(10, lines / 2 + 1));
        }
    }

    // An earlier widget package does not know the search.
    void findKey()
    {
        start("");
        view->forceActiveFocus();
        const auto press = [this] {
            QTest::keyClick(window.get(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        };
        press();
        QCOMPARE(take(), QByteArray("\x06"));
        QSignalSpy requested(view, SIGNAL(findRequested()));
        press();
        QCOMPARE(requested.size(), 1);
        view->setProperty("readOnly", true);
        press();
        QCOMPARE(requested.size(), 2);
        view->setProperty("readOnly", false);
        view->setProperty("builtInShortcuts", false);
        press();
        QCOMPARE(take(), QByteArray("\x06"));
        QCOMPARE(requested.size(), 2);
    }

    void doubleClickSelectsAWholeAddress()
    {
        const QString address = QStringLiteral("https://example.org/~me/a_b?x=1&y=%20+2#top");
        start("see " + address.toUtf8() + " (there)");
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, cell(8, 0));
        QCOMPARE(selected(), address);
    }
};
}

QTEST_MAIN(TestView)
#include "tst_view.moc"

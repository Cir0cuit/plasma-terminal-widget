// SPDX-License-Identifier: GPL-2.0-or-later
//
// The colour schemes and key layouts of lib/terminal.qrc are in the library.

#include "ColorScheme.h"
#include "KeyboardTranslator.h"

#include <QtTest>

using namespace Konsole;

class TestResources : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // By the name TerminalDisplay.cpp uses.
        Q_INIT_RESOURCE(terminal);
    }

    void colorSchemes()
    {
        QVERIFY(ColorSchemeManager::instance()->allColorSchemes().size() >= 13);
        QVERIFY(ColorSchemeManager::instance()->findColorScheme(QStringLiteral("Linux")));
    }

    void keyLayouts()
    {
        auto *manager = KeyboardTranslatorManager::instance();
        QVERIFY(manager->allTranslators().contains(QStringLiteral("default")));
        const auto *layout = manager->findTranslator(QStringLiteral("default"));
        QVERIFY(layout);
        QCOMPARE(layout->findEntry(Qt::Key_Backtab, Qt::ShiftModifier, KeyboardTranslator::AnsiState).text(), QByteArray("\x1b[Z"));
    }
};

QTEST_MAIN(TestResources)
#include "tst_resources.moc"

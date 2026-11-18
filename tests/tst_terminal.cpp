// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "KonsoleLauncher.h"

#include <QApplication>
#include <QSignalSpy>
#include <QtTest>

// Only ever runs `sh -c "exit 0"`; it checks that the terminal part loads, runs a program and reports when it ends.
class TerminalTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void theKonsolePartRunsAProgramAndSaysWhenItEnds()
    {
        if (!KonsoleLauncher::partAvailable()) {
            QSKIP("the Konsole part is not installed");
        }
        KonsoleLauncher launcher;
        QSignalSpy done(&launcher, &Wrangler::TerminalLauncher::finished);
        launcher.launch(QStringLiteral("test"), {QStringLiteral("sh"), QStringLiteral("-c"), QStringLiteral("exit 0")});
        QVERIFY2(done.wait(20000), "the terminal never reported that the program ended");
        QCOMPARE(done.count(), 1);
        // The window stays up after the program ends (for reading the output) until it is told the build worked.
        auto visibleWindows = [] {
            int n = 0;
            for (QWidget *w : QApplication::topLevelWidgets()) {
                n += w->isVisible();
            }
            return n;
        };
        QCOMPARE(visibleWindows(), 1);
        launcher.closeWindow();
        QTRY_COMPARE_WITH_TIMEOUT(visibleWindows(), 0, 5000);
    }
};

QTEST_MAIN(TerminalTest)
#include "tst_terminal.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "KonsoleLauncher.h"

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
    }
};

QTEST_MAIN(TerminalTest)
#include "tst_terminal.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/Preferences.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

class AutostartTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void theTrayStartsAtLoginThroughAnAutostartEntry()
    {
        QTemporaryDir dir;
        Preferences prefs(dir.filePath(QStringLiteral("rc")));
        prefs.setAutostartDir(dir.filePath(QStringLiteral("config/autostart")));
        QVERIFY(!prefs.trayAutostart());

        prefs.setTrayAutostart(true);
        QVERIFY(prefs.trayAutostart());
        QFile f(dir.filePath(QStringLiteral("config/autostart/")) + Preferences::autostartFileName());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(text.contains(QStringLiteral("Exec=wrangler --tray")));
        QVERIFY(text.contains(QStringLiteral("Type=Application")));

        prefs.setTrayAutostart(false);
        QVERIFY(!prefs.trayAutostart());
        QVERIFY(!f.exists());
    }

    void withoutAFolderNothingIsWritten()
    {
        QTemporaryDir dir;
        Preferences prefs(dir.filePath(QStringLiteral("rc")));
        prefs.setTrayAutostart(true);
        QVERIFY(!prefs.trayAutostart());
    }
};

QTEST_MAIN(AutostartTest)
#include "tst_autostart.moc"

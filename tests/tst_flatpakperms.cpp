// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakPermissions.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

class FlatpakPermsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void onlyAppsHavePermissions()
    {
        QCOMPARE(FlatpakPermissions::appIdForItem(QStringLiteral("app/org.kde.krita/x86_64/stable@system")),
                 QStringLiteral("org.kde.krita"));
        QCOMPARE(FlatpakPermissions::appIdForItem(QStringLiteral("app/org.gimp.GIMP/x86_64/stable@user")),
                 QStringLiteral("org.gimp.GIMP"));
        QVERIFY(FlatpakPermissions::appIdForItem(QStringLiteral("runtime/org.freedesktop.Platform/x86_64/24.08@system"))
                    .isEmpty());
        QVERIFY(FlatpakPermissions::appIdForItem(QStringLiteral("nonsense")).isEmpty());
    }
    void hostileIdsAreRefused()
    {
        QVERIFY(
            FlatpakPermissions::appIdForItem(QStringLiteral("app/foo.bar;rm -rf ~/x86_64/stable@system")).isEmpty());
        QVERIFY(FlatpakPermissions::appIdForItem(QStringLiteral("app/--help/x86_64/stable@system")).isEmpty());
        QVERIFY(!FlatpakPermissions::open(QStringLiteral("--evil")));
        QVERIFY(!FlatpakPermissions::open(QStringLiteral("a b.c")));
        QVERIFY(!FlatpakPermissions::open(QString()));
    }
    void commandOpensTheKcmOnThatApp()
    {
        QCOMPARE(FlatpakPermissions::command(QStringLiteral("org.kde.krita")),
                 (QStringList{QStringLiteral("kcmshell6"), QStringLiteral("kcm_flatpak"), QStringLiteral("--args"),
                              QStringLiteral("org.kde.krita")}));
    }
    void findsTheKcmPluginInAGivenFolder()
    {
        QTemporaryDir d;
        QVERIFY(QDir(d.path()).mkpath(QStringLiteral("x")));
        QFile f(d.filePath(QStringLiteral("x/kcm_flatpak.so")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QCOMPARE(FlatpakPermissions::available({d.filePath(QStringLiteral("x"))}), true);
        QTemporaryDir empty;
        // An empty extra folder cannot make it appear (the real folders may or may not have it).
        const bool real = FlatpakPermissions::available();
        QCOMPARE(FlatpakPermissions::available({empty.path()}), real);
    }
};

QTEST_GUILESS_MAIN(FlatpakPermsTest)
#include "tst_flatpakperms.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakOps.h"

#include <QtTest>

using namespace Wrangler;

class FlatpakOpsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void refIdsRoundTrip()
    {
        const FlatpakRefId r = FlatpakRefId::fromItemId(QStringLiteral("app/org.kde.krita/x86_64/stable@system"));
        QCOMPARE(r.kind, QStringLiteral("app"));
        QCOMPARE(r.name, QStringLiteral("org.kde.krita"));
        QCOMPARE(r.arch, QStringLiteral("x86_64"));
        QCOMPARE(r.branch, QStringLiteral("stable"));
        QCOMPARE(r.installation, QStringLiteral("system"));
        QCOMPARE(r.itemId(), QStringLiteral("app/org.kde.krita/x86_64/stable@system"));
        QCOMPARE(r.full(), QStringLiteral("app/org.kde.krita/x86_64/stable"));
    }

    void commandLinesNameTheInstallation()
    {
        QCOMPARE(FlatpakOps::installCommandLine(QStringLiteral("system"), QStringLiteral("flathub"),
                                                QStringLiteral("app/org.kde.krita/x86_64/stable")),
                 QStringLiteral("flatpak install --system -y flathub app/org.kde.krita/x86_64/stable"));
        QCOMPARE(FlatpakOps::installCommandLine(QStringLiteral("user"), QStringLiteral("flathub"),
                                                QStringLiteral("app/x/x86_64/stable")),
                 QStringLiteral("flatpak install --user -y flathub app/x/x86_64/stable"));
    }

    void permissionsAreDescribedInPlainWords()
    {
        const QStringList p = FlatpakOps::describePermissions(
            QStringLiteral("[Application]\nname=org.x.App\n\n[Context]\nshared=network;ipc;\nsockets=wayland;fallback-"
                           "x11;pulseaudio;\ndevices=dri;\nfilesystems=xdg-download;home;\n"));
        const QString all = p.join(QLatin1Char('|'));
        QVERIFY(all.contains(QStringLiteral("Network")));
        QVERIFY(all.contains(QStringLiteral("Audio")));
        QVERIFY(all.contains(QStringLiteral("Graphics")));
        QVERIFY(all.contains(QStringLiteral("home folder")));
        QVERIFY(all.contains(QStringLiteral("xdg-download")));
        QVERIFY(!all.contains(QStringLiteral("X11"))); // fallback-x11 is not a weakness

        QVERIFY(FlatpakOps::describePermissions(QStringLiteral("[Context]\nsockets=x11;\n"))
                    .join(QLatin1Char('|'))
                    .contains(QStringLiteral("X11")));
        QVERIFY(FlatpakOps::describePermissions(QStringLiteral("[Context]\nfilesystems=host;\n"))
                    .join(QLatin1Char('|'))
                    .contains(QStringLiteral("whole file system")));
        QCOMPARE(FlatpakOps::describePermissions(QStringLiteral("[Application]\nname=x\n")),
                 QStringList{QStringLiteral("No special permissions")});
    }

    // Opt-in: it asks the Flathub remote on this machine, so it needs the network. Planning only; nothing is installed.
    void livePlanListsTheRuntimesAKritaInstallWouldAdd()
    {
        if (qEnvironmentVariableIsEmpty("WRANGLER_NETWORK_TESTS")) {
            QSKIP("set WRANGLER_NETWORK_TESTS=1 to ask the real Flathub remote");
        }
        const FlatpakOps::FlatpakPlan plan = FlatpakOps::planInstall(
            QStringLiteral("system"), QStringLiteral("flathub"), QStringLiteral("app/org.kde.krita/x86_64/stable"));
        QVERIFY2(plan.ok, qPrintable(plan.error));
        QVERIFY(!plan.operations.isEmpty());
        QCOMPARE(plan.operations.last().ref, QStringLiteral("app/org.kde.krita/x86_64/stable"));
        QVERIFY(plan.downloadBytes > 0);
    }
};

QTEST_GUILESS_MAIN(FlatpakOpsTest)
#include "tst_flatpakops.moc"

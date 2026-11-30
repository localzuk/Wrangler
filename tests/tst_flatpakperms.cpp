// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakPermissions.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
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

    // What a sandbox allows, in words and grouped: the broad ones are marked.
    void permissionsInPlainWords()
    {
        const QList<FlatpakPermissions::Entry> e = FlatpakPermissions::describe(QStringLiteral(
            "[Application]\nname=org.example.App\n\n[Context]\nshared=network;ipc;\n"
            "sockets=x11;wayland;pulseaudio;ssh-auth;\ndevices=dri;\nfilesystems=home:ro;xdg-download;~/Games:create;\n"
            "features=bluetooth;\n\n[Session Bus Policy]\norg.freedesktop.Notifications=talk\n"
            "org.freedesktop.portal.Desktop=talk\norg.example.Other=talk\norg.example.Seen=see\n"
            "\n[System Bus Policy]\norg.freedesktop.UPower=talk\n"));
        auto find = [&e](const QString &title) {
            for (const auto &x : e) {
                if (x.title == title) {
                    return x;
                }
            }
            return FlatpakPermissions::Entry{};
        };
        QCOMPARE(find(QStringLiteral("Internet and local network")).group, QStringLiteral("network"));
        // Read-only home is not marked broad; read-write would be.
        const auto home = find(QStringLiteral("Your whole home folder"));
        QCOMPARE(home.detail, QStringLiteral("Read only"));
        QVERIFY(!home.broad);
        QCOMPARE(find(QStringLiteral("Downloads folder")).detail, QStringLiteral("Read and write"));
        QCOMPARE(find(QStringLiteral("The folder Games in your home")).detail,
                 QStringLiteral("Read and write, and it may create the folder"));
        QVERIFY(find(QStringLiteral("X11 windowing system")).broad); // x11 without fallback-x11
        QCOMPARE(find(QStringLiteral("Graphics acceleration")).group, QStringLiteral("devices"));
        QCOMPARE(find(QStringLiteral("Sound and microphone")).group, QStringLiteral("sound"));
        QCOMPARE(find(QStringLiteral("Your SSH keys")).group, QStringLiteral("services"));
        QCOMPARE(find(QStringLiteral("Bluetooth")).group, QStringLiteral("features"));
        // Portals and names it may only see are left out; known names read as words.
        QCOMPARE(find(QStringLiteral("Talks to other programs")).detail,
                 QStringLiteral("Notifications, org.example.Other"));
        QCOMPARE(find(QStringLiteral("Talks to system services")).detail, QStringLiteral("Battery status"));
    }

    void broadAccessIsMarked()
    {
        const auto e = FlatpakPermissions::describe(
            QStringLiteral("[Context]\nfilesystems=host;\ndevices=all;\nsockets=session-bus;wayland;fallback-x11;\n"
                           "[Session Bus Policy]\norg.freedesktop.Flatpak=talk\n"));
        QStringList broad;
        for (const auto &x : e) {
            if (x.broad) {
                broad << x.title;
            }
        }
        QCOMPARE(broad, (QStringList{QStringLiteral("All your files and the system's"), QStringLiteral("All devices"),
                                     QStringLiteral("Every program in your session"),
                                     QStringLiteral("Run programs outside its sandbox")}));
        // Wayland with an X11 fallback is the normal, well isolated case.
        bool display = false;
        for (const auto &x : e) {
            display = display || (x.title == QStringLiteral("Shows windows") && !x.broad);
        }
        QVERIFY(display);
    }

    // Overrides can take a permission away with "!": what is left is what is shown.
    void overridesCanTakePermissionsAway()
    {
        const auto e = FlatpakPermissions::describe(
            QStringLiteral("[Context]\nshared=network;!network;\nfilesystems=!home;xdg-music:ro;\n"));
        QCOMPARE(e.size(), 1);
        QCOMPARE(e.first().title, QStringLiteral("Music folder"));
        QVERIFY(FlatpakPermissions::describe(QString()).isEmpty());
        const QVariantList v = FlatpakPermissions::toVariant(e);
        QCOMPARE(v.first().toMap().value(QStringLiteral("groupName")).toString(), QStringLiteral("Files"));
    }

    void installedPermissionsRefusesOddIds()
    {
        QVERIFY(FlatpakPermissions::installedPermissions(QStringLiteral("runtime/org.kde.Platform/x86_64/6.8@system"))
                    .isEmpty());
        QVERIFY(FlatpakPermissions::installedPermissions(QStringLiteral("app/--help/x86_64/stable@system")).isEmpty());
        QVERIFY(FlatpakPermissions::installedPermissions(QStringLiteral("app/org.a.b/x86_64/stable@--user")).isEmpty());
    }

    // These icons are named in C++, where the UI audit does not look.
    void permissionIconsExistInBreeze()
    {
        if (!QDir(QStringLiteral("/usr/share/icons/breeze")).exists()) {
            QSKIP("the Breeze icon theme is not installed");
        }
        const auto e = FlatpakPermissions::describe(QStringLiteral(
            "[Context]\nshared=network;\nfilesystems=host;xdg-music;\ndevices=dri;input;usb;kvm;\n"
            "sockets=x11;pulseaudio;cups;pcsc;ssh-auth;gpg-agent;session-bus;system-bus;\n"
            "features=bluetooth;devel;multiarch;\n[Session Bus Policy]\norg.freedesktop.Flatpak=talk\na.b=talk\n"
            "[System Bus Policy]\nc.d=talk\n"));
        const auto all = FlatpakPermissions::describe(QStringLiteral("[Context]\ndevices=all;\nsockets=wayland;\n"));
        for (const auto &x : e + all) {
            bool found = false;
            for (const char *sub : {"actions", "apps", "places", "status", "categories", "devices", "preferences"}) {
                for (const char *size : {"16", "22", "24", "32"}) {
                    found = found || QFileInfo::exists(QStringLiteral("/usr/share/icons/breeze/%1/%2/%3.svg")
                                                           .arg(QLatin1String(sub), QLatin1String(size), x.icon));
                }
            }
            QVERIFY2(found, qPrintable(x.icon));
        }
    }
};

QTEST_GUILESS_MAIN(FlatpakPermsTest)
#include "tst_flatpakperms.moc"

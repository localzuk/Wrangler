// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/AboutInfo.h"

#include <KAboutData>

#include <QObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

#include <AppStreamQt/utils.h>
#include <alpm.h>
#include <flatpak.h>
#include <graphviz/graphviz_version.h>
#include <yaml.h>

namespace Wrangler
{
namespace
{
// The SQLite inside Qt's driver, which may not be the system's: ask it.
QString sqliteVersion()
{
    const QString name = QStringLiteral("wrangler-about-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString version;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(QStringLiteral(":memory:"));
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("SELECT sqlite_version()")) && q.next()) {
                version = q.value(0).toString();
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(name);
    return version;
}
} // namespace

void addAboutComponents(KAboutData &about)
{
    // Libraries Wrangler links.
    about.addComponent(QStringLiteral("libalpm"), QObject::tr("pacman's library: reads and changes Arch packages"),
                       QString::fromUtf8(alpm_version()), QStringLiteral("https://pacman.archlinux.page/"),
                       KAboutLicense::GPL_V2);
    about.addComponent(
        QStringLiteral("libflatpak"), QObject::tr("Reads and changes Flatpak apps and runtimes"),
        QStringLiteral("%1.%2.%3").arg(FLATPAK_MAJOR_VERSION).arg(FLATPAK_MINOR_VERSION).arg(FLATPAK_MICRO_VERSION),
        QStringLiteral("https://flatpak.org/"), KAboutLicense::LGPL_V2_1);
    about.addComponent(QStringLiteral("AppStream"), QObject::tr("App names, descriptions, screenshots and categories"),
                       AppStream::Utils::currentAppStreamVersion(),
                       QStringLiteral("https://www.freedesktop.org/wiki/Distributions/AppStream/"),
                       KAboutLicense::LGPL_V2_1);
    about.addComponent(
        QStringLiteral("Graphviz"), QObject::tr("Lays out the dependency graphs (Eclipse Public License 1.0)"),
        QStringLiteral(PACKAGE_VERSION), QStringLiteral("https://graphviz.org/"), KAboutLicense::Unknown);
    about.addComponent(QStringLiteral("libyaml"), QObject::tr("Reads Wrangler's category rules and Bottles' settings"),
                       QString::fromUtf8(yaml_get_version_string()), QStringLiteral("https://pyyaml.org/wiki/LibYAML"),
                       KAboutLicense::MIT);
    about.addComponent(QStringLiteral("SQLite"), QObject::tr("The search index of every source (public domain)"),
                       sqliteVersion(), QStringLiteral("https://sqlite.org/"), KAboutLicense::Unknown);
    about.addComponent(QStringLiteral("Kirigami Addons"), QObject::tr("Parts of the interface, such as this page"),
                       QString(), QStringLiteral("https://invent.kde.org/libraries/kirigami-addons"),
                       KAboutLicense::LGPL_V2_1);

    // Programs Wrangler runs (the optional ones only when they are installed).
    about.addComponent(QStringLiteral("squashfs-tools"),
                       QObject::tr("unsquashfs: reads an AppImage's name and icon without running it"), QString(),
                       QStringLiteral("https://github.com/plougher/squashfs-tools"), KAboutLicense::GPL_V2);
    about.addComponent(QStringLiteral("snapd"), QObject::tr("Installs, updates and removes snaps"), QString(),
                       QStringLiteral("https://snapcraft.io/docs/installing-snapd"), KAboutLicense::GPL_V3);
    about.addComponent(QStringLiteral("paru"), QObject::tr("Builds AUR packages (optional)"), QString(),
                       QStringLiteral("https://github.com/Morganamilo/paru"), KAboutLicense::GPL_V3);
    about.addComponent(QStringLiteral("yay"), QObject::tr("Builds AUR packages (optional)"), QString(),
                       QStringLiteral("https://github.com/Jguer/yay"), KAboutLicense::GPL_V3);
    about.addComponent(QStringLiteral("Konsole"), QObject::tr("Shows AUR builds inside the window (optional)"),
                       QString(), QStringLiteral("https://konsole.kde.org/"), KAboutLicense::GPL_V2);
    about.addComponent(QStringLiteral("AppImageUpdate"),
                       QObject::tr("Updates AppImages that carry update information (optional)"), QString(),
                       QStringLiteral("https://github.com/AppImageCommunity/AppImageUpdate"), KAboutLicense::MIT);
    about.addComponent(QStringLiteral("Firejail"), QObject::tr("Runs AppImages in a sandbox (optional)"), QString(),
                       QStringLiteral("https://firejail.wordpress.com/"), KAboutLicense::GPL_V2);

    // Online services Wrangler reads from.
    about.addCredit(QStringLiteral("Flathub"), QObject::tr("Flatpak apps and their details"), QString(),
                    QStringLiteral("https://flathub.org/"));
    about.addCredit(QStringLiteral("Snap Store"), QObject::tr("Snaps and their details, through snapd"), QString(),
                    QStringLiteral("https://snapcraft.io/store"));
    about.addCredit(QStringLiteral("Arch User Repository"), QObject::tr("Community package recipes"), QString(),
                    QStringLiteral("https://aur.archlinux.org/"));
    about.addCredit(QStringLiteral("Arch Linux news"), QObject::tr("Read before each system upgrade"), QString(),
                    QStringLiteral("https://archlinux.org/news/"));
    about.addCredit(QStringLiteral("AppImageHub"), QObject::tr("The community AppImage catalogue and its icons"),
                    QString(), QStringLiteral("https://appimage.github.io/"));
    about.addCredit(QStringLiteral("ProtonDB"), QObject::tr("How well Windows games run through Proton"), QString(),
                    QStringLiteral("https://www.protondb.com/"));
    about.addCredit(QStringLiteral("umu database"),
                    QObject::tr("Matches other launchers' games to Steam, from Heroic's copy"), QString(),
                    QStringLiteral("https://github.com/Open-Wine-Components/umu-database"));
}
} // namespace Wrangler

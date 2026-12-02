// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImagePaths.h"

#include "model/SettingsFile.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

namespace Wrangler
{
namespace
{
const QString kGroup = QStringLiteral("AppImageLibrary");
}

void AppImagePaths::applyConfig()
{
    QSettings cfg(configFile, QSettings::IniFormat);
    cfg.beginGroup(kGroup);
    const QString saved = cfg.value(QStringLiteral("path")).toString();
    const QStringList extras = cfg.value(QStringLiteral("alsoScan")).toStringList();
    if (saved.isEmpty() || !QDir::isAbsolutePath(saved)) {
        return;
    }
    // Keep the other folders (Downloads) the defaults had, in order, behind the library and the old folders.
    const QString oldLibrary = library;
    QStringList rest = scanFolders;
    rest.removeAll(oldLibrary);
    library = QDir::cleanPath(saved);
    QStringList folders{library};
    for (const QString &e : extras) {
        if (QDir::isAbsolutePath(e) && !folders.contains(QDir::cleanPath(e))) {
            folders << QDir::cleanPath(e);
        }
    }
    for (const QString &r : std::as_const(rest)) {
        if (!folders.contains(r)) {
            folders << r;
        }
    }
    scanFolders = folders;
}

QStringList AppImagePaths::savedExtraFolders(const QString &file)
{
    QSettings cfg(file, QSettings::IniFormat);
    cfg.beginGroup(kGroup);
    return cfg.value(QStringLiteral("alsoScan")).toStringList();
}

bool AppImagePaths::saveLibrary(const QString &file, const QString &lib, const QStringList &alsoScan)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSettings cfg(file, QSettings::IniFormat);
    cfg.beginGroup(kGroup);
    cfg.setValue(QStringLiteral("path"), lib);
    QStringList extras;
    for (const QString &e : alsoScan) {
        if (!e.isEmpty() && QDir::cleanPath(e) != QDir::cleanPath(lib) && !extras.contains(QDir::cleanPath(e))) {
            extras << QDir::cleanPath(e);
        }
    }
    cfg.setValue(QStringLiteral("alsoScan"), extras);
    cfg.sync();
    return cfg.status() == QSettings::NoError;
}

AppImagePaths AppImagePaths::forHome()
{
    const QString home = QDir::homePath();
    AppImagePaths p;
    p.library = home + QStringLiteral("/Applications");
    p.scanFolders = {p.library, home + QStringLiteral("/Downloads")};
    p.applications = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    p.icons = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/icons/hicolor");
    p.autostart =
        QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart");
    p.desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    p.relatedRoots = {home + QStringLiteral("/.config"), home + QStringLiteral("/.local/share"),
                      home + QStringLiteral("/.cache")};
    p.configFile = SettingsFile::defaultPath();
    p.cacheFile = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
                  QStringLiteral("/wrangler/appimage.json");
    return p;
}

AppImagePaths AppImagePaths::sandbox(const QString &root)
{
    AppImagePaths p;
    p.library = root + QStringLiteral("/Applications");
    p.scanFolders = {p.library, root + QStringLiteral("/Downloads")};
    p.applications = root + QStringLiteral("/share/applications");
    p.icons = root + QStringLiteral("/share/icons/hicolor");
    p.autostart = root + QStringLiteral("/config/autostart");
    p.desktop = root + QStringLiteral("/Desktop");
    p.relatedRoots = {root + QStringLiteral("/config"), root + QStringLiteral("/share"),
                      root + QStringLiteral("/cache")};
    p.configFile = root + QStringLiteral("/settings.ini");
    p.cacheFile = root + QStringLiteral("/cache/appimage.json");
    p.useTrash = false;
    p.refreshCommand.clear();
    return p;
}
} // namespace Wrangler

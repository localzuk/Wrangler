// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakPermissions.h"

#include "backends/flatpak/FlatpakOps.h"

#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace Wrangler::FlatpakPermissions
{
namespace
{
bool validAppId(const QString &id)
{
    // Reverse-DNS names: letters, digits, underscore, dash and dots, at least two parts.
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]+(\\.[A-Za-z0-9_-]+)+$"));
    return id.size() <= 255 && re.match(id).hasMatch();
}
} // namespace

QString appIdForItem(const QString &itemId)
{
    const FlatpakRefId ref = FlatpakRefId::fromItemId(itemId);
    return (ref.kind == QLatin1String("app") && validAppId(ref.name)) ? ref.name : QString();
}

QStringList command(const QString &appId)
{
    return {QStringLiteral("kcmshell6"), QStringLiteral("kcm_flatpak"), QStringLiteral("--args"), appId};
}

bool available(const QStringList &extraPluginDirs)
{
    if (QStandardPaths::findExecutable(QStringLiteral("kcmshell6")).isEmpty() && extraPluginDirs.isEmpty()) {
        return false;
    }
    QStringList dirs = extraPluginDirs;
    for (const QString &base : QCoreApplication::libraryPaths()) {
        dirs << base + QStringLiteral("/plasma/kcms/systemsettings")
             << base + QStringLiteral("/plasma/kcms/systemsettings_qwidgets");
    }
    dirs << QLibraryInfo::path(QLibraryInfo::PluginsPath) + QStringLiteral("/plasma/kcms/systemsettings");
    for (const QString &d : std::as_const(dirs)) {
        if (QDir(d).exists() && !QDir(d).entryList({QStringLiteral("kcm_flatpak.*")}, QDir::Files).isEmpty()) {
            return true;
        }
    }
    return false;
}

bool open(const QString &appId)
{
    if (!validAppId(appId)) {
        return false;
    }
    const QStringList c = command(appId);
    return QProcess::startDetached(c.first(), c.mid(1));
}
} // namespace Wrangler::FlatpakPermissions

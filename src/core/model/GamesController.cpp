// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/GamesController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

namespace Wrangler
{
namespace
{
struct LauncherInfo {
    const char *id;
    const char *name;
    const char *program;
    const char *flatpakId;
};
const LauncherInfo kLaunchers[] = {{"steam", "Steam", "steam", "com.valvesoftware.Steam"},
                                   {"lutris", "Lutris", "lutris", "net.lutris.Lutris"},
                                   {"heroic", "Heroic Games Launcher", "heroic", "com.heroicgameslauncher.hgl"}};

const LauncherInfo *find(const QString &id)
{
    for (const LauncherInfo &l : kLaunchers) {
        if (id == QLatin1String(l.id)) {
            return &l;
        }
    }
    return nullptr;
}
} // namespace

GamesController::GamesController(const GamePaths &paths, QObject *parent) : QObject(parent), m_paths(paths)
{
    m_start = [](const QString &program, const QStringList &args) { return QProcess::startDetached(program, args); };
    m_have = [](const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); };
}

bool GamesController::haveNative(const QString &launcher) const
{
    const LauncherInfo *l = find(launcher);
    return l && m_have(QString::fromLatin1(l->program));
}

bool GamesController::haveFlatpak(const QString &launcher) const
{
    const LauncherInfo *l = find(launcher);
    if (!l) {
        return false;
    }
    const QString id = QString::fromLatin1(l->flatpakId);
    return QFileInfo::exists(m_paths.home + QStringLiteral("/.var/app/") + id) ||
           QFileInfo::exists(QStringLiteral("/var/lib/flatpak/app/") + id);
}

QVariantList GamesController::launchers() const
{
    QVariantList out;
    for (const LauncherInfo &l : kLaunchers) {
        const QString id = QString::fromLatin1(l.id);
        const bool native = haveNative(id), fp = haveFlatpak(id);
        out.append(QVariantMap{{QStringLiteral("id"), id},
                               {QStringLiteral("name"), QString::fromLatin1(l.name)},
                               {QStringLiteral("installed"), native || fp},
                               {QStringLiteral("native"), native},
                               {QStringLiteral("flatpak"), fp}});
    }
    return out;
}

bool GamesController::modify(const QString &launcher, const QString &id, bool flatpak)
{
    const LauncherInfo *l = find(launcher);
    if (!l) {
        return false;
    }
    const bool native = haveNative(launcher), fp = haveFlatpak(launcher);
    if (!native && !fp) {
        Q_EMIT notice(tr("%1 is not installed, so it cannot be opened.").arg(QString::fromLatin1(l->name)));
        return false;
    }
    const bool useFlatpak = (flatpak && fp) || !native;
    QStringList args;
    if (launcher == QLatin1String("steam")) {
        bool numeric = false;
        id.toLongLong(&numeric);
        // The game's own page in Steam has Properties and Uninstall under the gear menu.
        args << (numeric                            ? QStringLiteral("steam://nav/games/details/") + id
                 : id == QLatin1String("downloads") ? QStringLiteral("steam://open/downloads")
                                                    : QStringLiteral("steam://open/main"));
    }
    const bool ok = useFlatpak ? m_start(QStringLiteral("flatpak"),
                                         QStringList{QStringLiteral("run"), QString::fromLatin1(l->flatpakId)} + args)
                               : m_start(QString::fromLatin1(l->program), args);
    if (!ok) {
        Q_EMIT notice(tr("Could not start %1.").arg(QString::fromLatin1(l->name)));
    }
    return ok;
}

void GamesController::showFolder(const QString &path)
{
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else {
        Q_EMIT notice(tr("That folder is not on this machine any more."));
    }
}
} // namespace Wrangler

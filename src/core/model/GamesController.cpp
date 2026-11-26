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
                                   {"heroic", "Heroic Games Launcher", "heroic", "com.heroicgameslauncher.hgl"},
                                   {"curseforge", "CurseForge", "curseforge", ""},
                                   {"prism", "Prism Launcher", "prismlauncher", "org.prismlauncher.PrismLauncher"},
                                   {"bottles", "Bottles", "bottles", "com.usebottles.bottles"},
                                   {"itch", "itch.io app", "itch", "io.itch.itch"}};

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

QString GamesController::appImageOf(const QString &launcher) const
{
    // CurseForge ships as an AppImage the user keeps in a folder of their choice; the usual one is ~/Applications.
    if (launcher != QLatin1String("curseforge")) {
        return {};
    }
    for (const QString &dir :
         {m_paths.home + QStringLiteral("/Applications"), m_paths.home + QStringLiteral("/.local/bin"),
          m_paths.home + QStringLiteral("/AppImages")}) {
        const QStringList found =
            QDir(dir).entryList({QStringLiteral("*urse*orge*.AppImage"), QStringLiteral("*URSE*ORGE*.AppImage")},
                                QDir::Files | QDir::Executable, QDir::Name);
        if (!found.isEmpty()) {
            return dir + QLatin1Char('/') + found.first();
        }
    }
    return {};
}

bool GamesController::haveNative(const QString &launcher) const
{
    const LauncherInfo *l = find(launcher);
    return l && (m_have(QString::fromLatin1(l->program)) || !appImageOf(launcher).isEmpty());
}

bool GamesController::haveFlatpak(const QString &launcher) const
{
    const LauncherInfo *l = find(launcher);
    if (!l) {
        return false;
    }
    const QString id = QString::fromLatin1(l->flatpakId);
    return !id.isEmpty() && QFileInfo::exists(m_paths.home + QStringLiteral("/.var/app/") + id) ||
           QFileInfo::exists(m_systemFlatpakDir + QLatin1Char('/') + id);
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

bool GamesController::haveSnap(const QString &launcher) const
{
    // Only Steam is offered as a Snap here.
    return launcher == QLatin1String("steam") && m_have(QStringLiteral("snap")) &&
           QFileInfo::exists(m_paths.home + QStringLiteral("/snap/steam"));
}

QString GamesController::describeFolder(const QString &path) const
{
    const QString kind = classifyLauncherFolder(path);
    const LauncherInfo *l = find(kind);
    return l ? QString::fromLatin1(l->name) : QString();
}

bool GamesController::installSteam(const QString &appid, const QString &variant)
{
    bool numeric = false;
    appid.toUInt(&numeric);
    return numeric && modify(QStringLiteral("steam"), QStringLiteral("install:") + appid, variant);
}

bool GamesController::modify(const QString &launcher, const QString &id, const QString &variant)
{
    const LauncherInfo *l = find(launcher);
    if (!l) {
        return false;
    }
    const bool native = haveNative(launcher), fp = haveFlatpak(launcher), snap = haveSnap(launcher);
    if (!native && !fp && !snap) {
        Q_EMIT notice(tr("%1 is not installed, so it cannot be opened.").arg(QString::fromLatin1(l->name)));
        return false;
    }
    // The copy that manages this entry, if it is there; else whichever copy is.
    const bool useSnap = (variant == QLatin1String("snap") && snap) || (!native && !fp && snap);
    const bool useFlatpak = !useSnap && ((variant == QLatin1String("flatpak") && fp) || !native);
    QStringList args;
    if (launcher == QLatin1String("steam")) {
        bool numeric = false;
        id.toLongLong(&numeric);
        // The game's own page in Steam has Properties and Uninstall under the gear menu.
        args << (id.startsWith(QLatin1String("install:")) ? QStringLiteral("steam://install/") + id.mid(8)
                 : numeric                                ? QStringLiteral("steam://nav/games/details/") + id
                 : id == QLatin1String("downloads")       ? QStringLiteral("steam://open/downloads")
                                                          : QStringLiteral("steam://open/main"));
    }
    bool ok = false;
    if (useSnap) {
        ok = m_start(QStringLiteral("snap"), QStringList{QStringLiteral("run"), QStringLiteral("steam")} + args);
    } else if (useFlatpak) {
        ok = m_start(QStringLiteral("flatpak"),
                     QStringList{QStringLiteral("run"), QString::fromLatin1(l->flatpakId)} + args);
    } else if (const QString appImage = appImageOf(launcher);
               !appImage.isEmpty() && !m_have(QString::fromLatin1(l->program))) {
        ok = m_start(appImage, args);
    } else {
        ok = m_start(QString::fromLatin1(l->program), args);
    }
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

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "games/GameScanner.h"

#include <QObject>
#include <QVariantList>

#include <functional>

namespace Wrangler
{
// Opens the launcher that manages a game (or a runtime it keeps). Wrangler never changes a game itself; that stays with
// the launcher, so its own records stay right. What is installed comes from GamesBackend, as part of the inventory.
class GamesController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList launchers READ launchers CONSTANT)
  public:
    // Starts a program and does not wait for it; false when it could not be started.
    using Starter = std::function<bool(const QString &program, const QStringList &args)>;

    explicit GamesController(const GamePaths &paths = GamePaths::system(), QObject *parent = nullptr);
    void setStarter(Starter s) { m_start = std::move(s); }
    // Where system-wide Flatpaks live (tests point this at a scratch folder).
    void setSystemFlatpakDir(const QString &dir) { m_systemFlatpakDir = dir; }
    // Replaces the check for installed launchers (tests).
    void setLauncherCheck(std::function<bool(const QString &program)> have) { m_have = std::move(have); }

    // [{id, name, installed, native, flatpak}] for Steam, Lutris, Heroic, CurseForge, Prism, Bottles and itch.
    QVariantList launchers() const;

    // Opens the launcher that manages this entry (Steam on the game's own page). False if it could not be started.
    // `variant` is "", "flatpak" or "snap": which copy of the launcher manages it.
    Q_INVOKABLE bool modify(const QString &launcher, const QString &id, const QString &variant = {});
    // Asks Steam to install a game (it shows its own window and waits for a yes). False if it could not be asked.
    Q_INVOKABLE bool installSteam(const QString &appid, const QString &variant = {});
    // What a folder the user is adding is: "Steam", "Lutris", "Heroic", "CurseForge", "Prism Launcher", "Bottles",
    // "itch.io app", or empty if it is none of them.
    Q_INVOKABLE QString describeFolder(const QString &path) const;
    // Where to look (for the Flatpak and Snap checks), kept in step with the backend.
    void setPaths(const GamePaths &paths) { m_paths = paths; }
    Q_INVOKABLE void showFolder(const QString &path);

  Q_SIGNALS:
    void notice(const QString &message);

  private:
    QString appImageOf(const QString &launcher) const; // the AppImage that is this launcher, or empty
    bool haveNative(const QString &launcher) const;
    bool haveFlatpak(const QString &launcher) const;
    bool haveSnap(const QString &launcher) const;

    GamePaths m_paths;
    QString m_systemFlatpakDir = QStringLiteral("/var/lib/flatpak/app");
    Starter m_start;
    std::function<bool(const QString &)> m_have;
};
} // namespace Wrangler

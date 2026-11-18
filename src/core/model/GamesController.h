// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "games/GameScanner.h"

#include <QObject>
#include <QVariantList>

#include <functional>

namespace Wrangler
{
// The Games page: what Steam, Lutris and Heroic have installed (games in one list, runtimes and tools in another),
// and a way to jump to the launcher that manages each one. Wrangler never changes a game itself; that stays with the
// launcher, so its own records stay right.
class GamesController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList games READ games NOTIFY changed)
    Q_PROPERTY(QVariantList runtimes READ runtimes NOTIFY changed)
    Q_PROPERTY(QVariantList launchers READ launchers NOTIFY changed)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
  public:
    // Starts a program and does not wait for it; false when it could not be started.
    using Starter = std::function<bool(const QString &program, const QStringList &args)>;

    explicit GamesController(const GamePaths &paths = GamePaths::system(), QObject *parent = nullptr);
    void setStarter(Starter s) { m_start = std::move(s); }
    // Replaces the check for installed launchers (tests).
    void setLauncherCheck(std::function<bool(const QString &program)> have) { m_have = std::move(have); }

    QVariantList games() const { return m_games; }
    QVariantList runtimes() const { return m_runtimes; }
    // [{id, name, installed, native, flatpak}] for Steam, Lutris and Heroic.
    QVariantList launchers() const;
    bool scanning() const { return m_scanning; }

    Q_INVOKABLE void refresh();
    // Opens the launcher that manages this entry (Steam on the game's own page). False if it could not be started.
    Q_INVOKABLE bool modify(const QString &launcher, const QString &id, bool flatpak);
    Q_INVOKABLE void showFolder(const QString &path);

  Q_SIGNALS:
    void changed();
    void scanningChanged();
    void notice(const QString &message);

  private:
    static QVariantMap toMap(const GameEntry &e);
    bool haveNative(const QString &launcher) const;
    bool haveFlatpak(const QString &launcher) const;

    GamePaths m_paths;
    Starter m_start;
    std::function<bool(const QString &)> m_have;
    QVariantList m_games, m_runtimes;
    bool m_scanning = false;
    int m_generation = 0;
};
} // namespace Wrangler

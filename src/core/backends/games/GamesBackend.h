// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "games/GameScanner.h"
#include "jobs/PendingWork.h"

#include <QMutex>

namespace Wrangler
{
// Read-only inventory of what Steam, Lutris and Heroic have installed: games as applications, and the runtimes and
// tools they keep as runtimes. Wrangler never changes them; the launcher that owns each one does.
class GamesBackend : public Backend
{
    Q_OBJECT
  public:
    explicit GamesBackend(const GamePaths &paths = GamePaths::system(), QObject *parent = nullptr);

    Source source() const override { return Source::Game; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

    Inventory readInventory() const;
    // Where to look (the standard folders and any the user added); takes effect on the next load.
    void setPaths(const GamePaths &paths);

    // An item's id packs what is needed to open its launcher again: "<launcher>:<id>", or "<launcher>@flatpak:<id>" /
    // "<launcher>@snap:<id>" when it is the Flatpak or Snap launcher's.
    static QString itemId(const GameEntry &e);
    struct Parsed {
        QString launcher;
        QString id;
        bool flatpak = false;
        bool snap = false;
    };
    static Parsed parseItemId(const QString &itemId);
    static QString launcherName(const QString &launcher);

  private:
    mutable QMutex m_mutex;
    GamePaths m_paths;
    PendingWork m_work;
};
} // namespace Wrangler

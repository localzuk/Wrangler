// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "games/GameScanner.h"
#include "jobs/PendingWork.h"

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

    // An item's id packs what is needed to open its launcher again: "<launcher>:<id>", or
    // "<launcher>@flatpak:<id>" when it is the Flatpak launcher's.
    static QString itemId(const GameEntry &e);
    struct Parsed {
        QString launcher;
        QString id;
        bool flatpak = false;
    };
    static Parsed parseItemId(const QString &itemId);
    static QString launcherName(const QString &launcher);

  private:
    GamePaths m_paths;
    PendingWork m_work;
};
} // namespace Wrangler

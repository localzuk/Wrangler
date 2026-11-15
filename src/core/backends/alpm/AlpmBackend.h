// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "jobs/PendingWork.h"

class QFileSystemWatcher;
class QTimer;

namespace Wrangler
{
// Read-only view of the pacman local database via libalpm. Reloads when pacman.log changes.
class AlpmBackend : public Backend
{
    Q_OBJECT
  public:
    explicit AlpmBackend(const QString &root = QStringLiteral("/"),
                         const QString &dbPath = QStringLiteral("/var/lib/pacman"),
                         const QString &logPath = QStringLiteral("/var/log/pacman.log"), QObject *parent = nullptr);

    Source source() const override { return Source::Native; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

    // Synchronous read; used by loadInstalled() on a worker thread and by tests.
    Inventory readInventory() const;

  private:
    QString m_root;
    QString m_dbPath;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_debounce = nullptr;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

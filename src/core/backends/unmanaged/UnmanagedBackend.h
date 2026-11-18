// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "jobs/PendingWork.h"
#include "unmanaged/UnmanagedScanner.h"

namespace Wrangler
{
// Read-only inventory of software installed by hand in /opt and /usr/local, which no package manager knows about.
// Removing it is a separate, confirmed action (UnmanagedController).
class UnmanagedBackend : public Backend
{
    Q_OBJECT
  public:
    explicit UnmanagedBackend(const UnmanagedRoots &roots = UnmanagedRoots::system(), QObject *parent = nullptr);

    Source source() const override { return Source::Unmanaged; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

    Inventory readInventory() const;
    const UnmanagedRoots &roots() const { return m_roots; }

  private:
    UnmanagedRoots m_roots;
    PendingWork m_work;
};
} // namespace Wrangler

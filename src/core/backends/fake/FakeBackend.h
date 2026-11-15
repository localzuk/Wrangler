// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"

namespace Wrangler
{
// Fixture-driven backend so UI work never waits on real package managers.
// Covers all sources, including a cross-source duplicate (Firefox) and an orphan.
class FakeBackend : public Backend
{
    Q_OBJECT
  public:
    explicit FakeBackend(QObject *parent = nullptr);

    Source source() const override { return Source::Native; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;

    static Inventory fixture();

  private:
    Inventory m_inventory;
};
} // namespace Wrangler

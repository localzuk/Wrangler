// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "categorise/Categoriser.h"

namespace Wrangler
{
// Merges several backends into one inventory, then categorises and flags cross-source duplicates.
class CompositeBackend : public Backend
{
    Q_OBJECT
  public:
    explicit CompositeBackend(QObject *parent = nullptr);

    // Takes ownership.
    void addBackend(Backend *backend);
    void setCategoriser(const Categoriser::Options &options);

    Source source() const override { return Source::Native; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

  private:
    QList<Backend *> m_backends;
    Categoriser::Options m_catOptions;
    bool m_haveCatOptions = false;
    Backend *backendFor(Source s) const;
};
} // namespace Wrangler

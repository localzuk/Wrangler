// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"
#include "model/InstallPlan.h"
#include "model/Item.h"

#include <QFuture>
#include <QObject>

namespace Wrangler
{
class Backend : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;

    virtual Source source() const = 0;
    virtual QFuture<Inventory> loadInstalled() = 0;
    virtual QFuture<QList<CatalogEntry>> loadCatalog() = 0;
    virtual QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) = 0;
    virtual QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) = 0;
    virtual QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) = 0;
    virtual Job *execute(const InstallPlan &plan) = 0;

    // Files belonging to an item, for the detail page. Synchronous; may be slow for huge items.
    virtual QStringList files(const Item &item) const
    {
        Q_UNUSED(item)
        return {};
    }

  Q_SIGNALS:
    // The installed state probably changed on disk; consumers should reload.
    void changed();
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "containers/ContainerEngine.h"
#include "jobs/PendingWork.h"

namespace Wrangler
{
// Read-only inventory of what a container engine (Podman) holds: images, containers and volumes, with the disk
// space each takes. Removal is a separate, confirmed action (ContainerController); the engine does the removing.
class ContainerBackend : public Backend
{
    Q_OBJECT
  public:
    explicit ContainerBackend(const QList<ContainerEngine> &engines = ContainerEngine::installed(),
                              QObject *parent = nullptr);
    explicit ContainerBackend(const ContainerEngine &engine, QObject *parent = nullptr)
        : ContainerBackend(QList<ContainerEngine>{engine}, parent)
    {
    }

    Source source() const override { return Source::Container; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;

    Inventory readInventory() const;
    Inventory readInventory(const ContainerEngine &engine) const;

    // An item's id says what it is and which engine holds it: "podman:image:<id>", "docker:image:<id>",
    // "podman:container:<id>", "podman:volume:<name>".
    static QString itemId(const QString &engine, const ContainerObject &o);
    struct Parsed {
        QString engine;
        QString kind; // image | container | volume
        QString id;
    };
    static Parsed parseItemId(const QString &itemId);
    static ContainerObject::Type typeOf(const QString &kind);

  private:
    QList<ContainerEngine> m_engines;
    PendingWork m_work;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "containers/ContainerEngine.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "jobs/PendingWork.h"
#include "model/ItemListModel.h"

#include <QObject>
#include <QVariantMap>

namespace Wrangler
{
// Removing one image, container or volume. It says exactly what would happen and what stands in the way (a container
// still using an image, a running container, a volume in use), asks the engine for the facts at that moment, and then
// runs the engine's own rm command without force.
class ContainerController : public QObject
{
    Q_OBJECT
  public:
    ContainerController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                        const QList<ContainerEngine> &engines = ContainerEngine::installed(),
                        QObject *parent = nullptr);
    ContainerController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                        const ContainerEngine &engine, QObject *parent = nullptr)
        : ContainerController(inventory, queue, executors, QList<ContainerEngine>{engine}, parent)
    {
    }

    // {ok, title, kind, name, body, danger, blocked, blockers[], command, size}
    Q_INVOKABLE QVariantMap preview(const QString &refKey) const;
    // The same, asking the engine on a worker thread; the answer arrives via previewLoaded.
    Q_INVOKABLE void loadPreview(const QString &refKey);
    // Queues the removal; returns the job id, or 0 when something stands in the way (and says why in notice()).
    Q_INVOKABLE int remove(const QString &refKey);

  Q_SIGNALS:
    void notice(const QString &message);
    void previewLoaded(const QString &refKey, const QVariantMap &plan);

  private:
    ItemListModel *m_inventory;
    JobQueue *m_queue;
    Executors m_exec;
    // The engine that holds an item, by the program name its id starts with.
    ContainerEngine engineFor(const QString &program) const;
    QList<ContainerEngine> m_engines;
    static QVariantMap previewOf(const ItemRef &ref, const QVariantMap &details, const ContainerEngine &engine);

    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

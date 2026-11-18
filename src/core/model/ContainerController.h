// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "containers/ContainerEngine.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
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
                        const ContainerEngine &engine = ContainerEngine::podman(), QObject *parent = nullptr);

    // {ok, title, kind, name, body, danger, blocked, blockers[], command, size}
    Q_INVOKABLE QVariantMap preview(const QString &refKey) const;
    // Queues the removal; returns the job id, or 0 when something stands in the way (and says why in notice()).
    Q_INVOKABLE int remove(const QString &refKey);

  Q_SIGNALS:
    void notice(const QString &message);

  private:
    ItemListModel *m_inventory;
    JobQueue *m_queue;
    Executors m_exec;
    ContainerEngine m_engine;
};
} // namespace Wrangler

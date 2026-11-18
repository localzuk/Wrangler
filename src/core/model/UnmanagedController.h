// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "model/ItemListModel.h"
#include "unmanaged/UnmanagedScanner.h"

#include <QObject>
#include <QVariantMap>

namespace Wrangler
{
// Removing something that was installed by hand. Nothing tracks it, so nothing can bring it back: the preview says
// exactly which folder and which launchers would be deleted, and the helper (which re-checks every path as root)
// does the deleting.
class UnmanagedController : public QObject
{
    Q_OBJECT
  public:
    UnmanagedController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                        const UnmanagedRoots &roots = UnmanagedRoots::system(), QObject *parent = nullptr);

    // {ok, title, name, body, danger, blocked, blockers[], paths[], command, size, uninstaller}
    Q_INVOKABLE QVariantMap preview(const QString &refKey) const;
    // Queues the removal; returns the job id, or 0 when it cannot be done (and says why in notice()).
    Q_INVOKABLE int remove(const QString &refKey);
    // Opens the folder that holds it in the file manager.
    Q_INVOKABLE void showFolder(const QString &path) const;

  Q_SIGNALS:
    void notice(const QString &message);

  private:
    ItemListModel *m_inventory;
    JobQueue *m_queue;
    Executors m_exec;
    UnmanagedRoots m_roots;
};
} // namespace Wrangler

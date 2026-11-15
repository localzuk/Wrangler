// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "jobs/PendingWork.h"

namespace Wrangler
{
// Read-only AppImage inventory. Never executes an AppImage: metadata is read with unsquashfs
// at the squashfs offset computed from the ELF header.
class AppImageBackend : public Backend
{
    Q_OBJECT
  public:
    // The first folder is the library; duplicates elsewhere are flagged against it.
    explicit AppImageBackend(const QStringList &folders = defaultFolders(),
                             const QString &cacheFile = defaultCacheFile(), QObject *parent = nullptr);

    Source source() const override { return Source::AppImage; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

    Inventory readInventory() const;
    // The first folder is the library. Takes effect for the next scan.
    void setFolders(const QStringList &folders) { m_folders = folders; }

    static QStringList defaultFolders();
    static QString defaultCacheFile();
    // Offset of the squashfs image inside a type-2 AppImage, or -1.
    static qint64 squashfsOffset(const QString &path);

  private:
    QStringList m_folders;
    QString m_cacheFile;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

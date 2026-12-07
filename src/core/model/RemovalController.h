// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImagePaths.h"
#include "containers/ContainerEngine.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "model/ItemListModel.h"

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace Wrangler
{
// Previews and queues removals and cleanups. A preview is computed from the dependency graph and never changes
// anything; a confirm recomputes the plan itself (it does not trust what the UI shows) and queues jobs.
class RemovalController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool dryRun READ dryRun CONSTANT)
    Q_PROPERTY(bool helperInstalled READ helperInstalled CONSTANT)
    Q_PROPERTY(QVariantList sections READ sections NOTIFY sectionsChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
  public:
    RemovalController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                      const AppImagePaths &appImagePaths, QObject *parent = nullptr);

    bool dryRun() const { return m_exec.mode() == Executors::DryRun; }
    Executors executors() const { return m_exec; }
    // Which container engine the cleanup of unused images asks (tests give it a fake).
    void setContainerEngine(const ContainerEngine &engine) { m_containerEngines = {engine}; }
    void setContainerEngines(const QList<ContainerEngine> &engines) { m_containerEngines = engines; }
    bool helperInstalled() const;
    QVariantList sections() const { return m_sections; }
    bool scanning() const { return m_scanning; }

    // refKeys of items; the plan is the same one pacman -Rs would make when `withDeps`.
    Q_INVOKABLE QVariantMap preview(const QStringList &refKeys, bool withDeps, bool alsoConfig) const;
    // What removing the old copy in a source switch would take away: preview() for packages, Flatpaks and snaps, and
    // the files for an AppImage.
    QVariantMap switchPreview(const QString &refKey) const;
    // Queues the removal. Returns how many jobs were queued (0: blocked, empty or unsupported).
    Q_INVOKABLE int remove(const QStringList &refKeys, bool withDeps, bool alsoConfig);

    // The jobs a removal would run, in order, without queueing them (so a bigger task can include it). When nothing
    // can be removed the list is empty and `problem` says why. Unlike remove(), it covers AppImages: the files and
    // what Wrangler made for them (a source switch removes the old copy whatever it is).
    QList<JobSpec> removalSpecs(const QStringList &refKeys, bool withDeps, bool alsoConfig, QString *problem) const;

    Q_INVOKABLE void scan();
    Q_INVOKABLE QVariantMap previewSection(const QString &sectionId, const QStringList &selectedKeys) const;
    Q_INVOKABLE int cleanSection(const QString &sectionId, const QStringList &selectedKeys);

  Q_SIGNALS:
    void sectionsChanged();
    void scanningChanged();

  private:
    struct SectionData {
        QHash<QString, QVariantMap> items; // key -> item as shown
        QStringList cacheFiles;            // pacman-cache section
    };
    QVariantMap previewFor(const QList<int> &targets, bool withDeps, bool alsoConfig) const;
    int queueRemoval(const QList<int> &targets, bool withDeps, bool alsoConfig, const QString &title);
    // `appImages`: AppImages are removed too (switching sources); otherwise they are left to the AppImages page.
    QList<JobSpec> specsFor(const QList<int> &targets, bool withDeps, bool alsoConfig, const QString &title,
                            QString *problem, bool appImages = false) const;

    ItemListModel *m_inventory;
    JobQueue *m_queue;
    Executors m_exec;
    AppImagePaths m_appImagePaths;
    QList<ContainerEngine> m_containerEngines = ContainerEngine::installed();
    ContainerEngine containerEngine(const QString &program) const;
    QVariantList m_sections;
    QHash<QString, SectionData> m_data;
    bool m_scanning = false;
};
} // namespace Wrangler

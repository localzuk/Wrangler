// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImageManager.h"
#include "appimage/AppImageUpdater.h"
#include "jobs/PendingWork.h"

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace Wrangler
{
// QML-facing facade over the AppImage manager. Anything that touches files or the network runs off the
// UI thread and reports back through signals; nothing happens until the user asks for it.
class AppImageController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString library READ library NOTIFY libraryChanged)
    Q_PROPERTY(QStringList scanFolders READ scanFolders NOTIFY libraryChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)             // AppImages in the library
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY itemsChanged) // found elsewhere (e.g. ~/Downloads)
    Q_PROPERTY(QVariantList issues READ issues NOTIFY issuesChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged) // bumps whenever any state() may have changed
  public:
    explicit AppImageController(const AppImagePaths &paths, QObject *parent = nullptr);

    QString library() const { return m_paths.library; }
    QStringList scanFolders() const { return m_paths.scanFolders; }
    bool busy() const { return m_busy > 0; }
    QVariantList items() const { return m_items; }
    QVariantList suggestions() const { return m_suggestions; }
    QVariantList issues() const { return m_issues; }
    int revision() const { return m_revision; }

    Q_INVOKABLE void refresh(); // rescan the library and the folders next to it
    Q_INVOKABLE void checkHealth();

    // Where the library lives. plan first (what would move, and whether the folder is usable), then change.
    // `folder` may be a path or a file:// URL as a folder dialog returns it.
    Q_INVOKABLE QVariantMap
    planLibraryChange(const QString &folder) const; // {ok, error, folder, count, bytes, names, clashes, sameVolume}
    Q_INVOKABLE void changeLibrary(const QString &folder, bool moveExisting);

    // Import
    Q_INVOKABLE void importFile(const QString &path, bool move);
    Q_INVOKABLE void importAndAddToMenu(const QString &path);
    Q_INVOKABLE bool discardDuplicate(const QString &path); // moves a stray, already-imported copy to the trash

    // Integration
    Q_INVOKABLE QVariantMap state(const QString &path) const;
    Q_INVOKABLE void setInMenu(const QString &path, bool on);
    Q_INVOKABLE void setShortcut(const QString &path, bool on);
    Q_INVOKABLE void setAutostart(const QString &path, bool on);
    Q_INVOKABLE void saveSettings(const QString &path, const QString &args, const QString &envText, bool firejail);
    Q_INVOKABLE void runOnce(const QString &path);

    // Removal: review first, then confirm with the folders the user ticked.
    Q_INVOKABLE QVariantMap planRemoval(const QString &path) const;
    Q_INVOKABLE void remove(const QString &path, const QStringList &relatedChosen);

    // Health
    Q_INVOKABLE void fixIssue(int index);
    Q_INVOKABLE void fixAllIssues();

    // Updates (network only when these are called)
    Q_INVOKABLE void checkUpdate(const QString &path);
    Q_INVOKABLE void update(const QString &path);
    Q_INVOKABLE void rollback(const QString &path);

    AppImageUpdater *updater() { return &m_updater; }

  Q_SIGNALS:
    void busyChanged();
    void itemsChanged();
    void issuesChanged();
    void revisionChanged();
    void libraryChanged();
    void libraryMoveProgress(int done, int total, const QString &name);
    void changed(); // the set of installed AppImages changed; reload the inventory
    void operationFinished(const QString &operation, bool ok, const QString &message, const QString &path);
    void updateChecked(const QString &path, const QVariantMap &result);
    void updateProgress(const QString &path, double received, double total);

  private:
    void run(const QString &operation, std::function<OpResult()> work, bool inventoryChanged = true);
    void bump();

    AppImagePaths m_paths;
    AppImageManager m_manager;
    AppImageUpdater m_updater;
    QVariantList m_items, m_suggestions, m_issues;
    QList<HealthIssue> m_issueList;
    QHash<QString, UpdateCheck> m_checks;
    int m_busy = 0;
    int m_revision = 0;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

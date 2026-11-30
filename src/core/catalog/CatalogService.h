// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/BrowseFilter.h"
#include "catalog/CatalogIndex.h"
#include "catalog/Matcher.h"
#include "jobs/PendingWork.h"

#include <QDateTime>
#include <QObject>

#include <functional>

namespace Wrangler
{
// Search over the catalogue: the local index, the Snap store (cached, only when allowed), related entries from
// other sources, then grouped into apps. Index rebuilds and store queries happen off the UI thread.
class CatalogService : public QObject
{
    Q_OBJECT
  public:
    struct Settings {
        bool allowSnapStore = true; // may snapd be asked about names that are not cached?
        bool allowAur = false;      // may aur.archlinux.org be asked? it sees the search words
        QString aurBase = QStringLiteral("https://aur.archlinux.org");
        quint32 sourceMask = 0xFFFF; // which sources to show
        qint64 snapCacheSeconds = 6 * 3600;
        QString snapSocket = QStringLiteral("/run/snapd.socket");
    };

    explicit CatalogService(const QString &indexPath, QObject *parent = nullptr);

    // A change of which sources are shown changes the category counts: the status is worked out again.
    void setSettings(const Settings &s);
    Settings settings() const { return m_settings; }
    void setOverrides(const Matcher::Overrides &o) { m_overrides = o; }
    void setBuildOptions(const CatalogIndex::BuildOptions &o) { m_build = o; }
    CatalogIndex::BuildOptions buildOptions() const { return m_build; }
    const CatalogIndex &index() const { return m_index; }

    // Blocking; the async versions below call these on a worker thread.
    QList<CatalogApp> searchBlocking(const QString &text, int maxApps = 60, const BrowseFilter &bf = {});
    bool rebuildBlocking(QString *error = nullptr);

    // Exploring by category (see CatalogCategories.h): the categories with how many apps each holds, and one
    // category's apps, A to Z, optionally narrowed by `filter`. Only what is already in the index; no network.
    struct CategoryInfo {
        QString key, name, icon;
        int count = 0;
    };
    QList<CategoryInfo> categoryInfos() const; // blocking: reads the index
    QList<CategoryInfo> categoryInfos(quint32 sourceMask) const;

    // What the UI shows about the index, read off the UI thread so a page never waits on the database (another thread
    // may be writing to it, which locks it for seconds). `known` stays false until the first read has finished.
    struct Status {
        bool known = false;
        bool ready = false; // an index with entries in the current format
        int count = 0;
        QDateTime builtAt;
        QList<CategoryInfo> categories;
    };
    Status status() const { return m_status; }
    void refreshStatus(); // result via statusChanged
    Status statusBlocking() const;
    // The Overview's suggestions, like Discover's home page: `pickIds` (an editors' list of AppStream ids) in its
    // order; the most rated; the most recently released; the best rated games. At most `each` of every kind.
    struct Showcase {
        QList<CatalogApp> picks, popular, recent, games;
    };
    Showcase showcaseBlocking(const QStringList &pickIds, int each) const;
    void showcase(const QStringList &pickIds, int each); // result via showcaseReady
    // Every app in the category (A to Z), or one page of them: `offset` apps in, at most `limit` (-1: all). `total` is
    // how many apps match in all, so a pager can say "51 to 100 of 635".
    QList<CatalogApp> browseCategoryBlocking(const QString &key, const QString &filter = {}, int offset = 0,
                                             int limit = -1, int *total = nullptr, const BrowseFilter &bf = {});
    void browseCategory(const QString &key, const QString &filter = {}, int offset = 0, int limit = -1,
                        const BrowseFilter &bf = {}); // result via categoryFinished

    void search(const QString &text,
                const BrowseFilter &bf = {}); // result via searchFinished; a newer search supersedes an older one
    // Writes freshly fetched ratings into the index, off the UI thread; `ratingsApplied` follows.
    void applyRatings(const QHash<QString, Rating> &ratings);
    // Rebuilds on a worker thread. `prepare`, if given, runs there first to fill in the build options (reading caches
    // and launcher libraries is file work too); the options it fills in are kept for the next rebuild.
    void rebuild(std::function<void(CatalogIndex::BuildOptions &)> prepare = {}); // result via rebuilt

    bool needsBuild() const; // no index yet; blocking (the UI asks status() instead)

  Q_SIGNALS:
    void searchFinished(const QString &text, const QList<Wrangler::CatalogApp> &apps);
    void categoryFinished(const QString &key, const QString &filter, const QList<Wrangler::CatalogApp> &apps,
                          int total);
    void rebuilt(bool ok, const QString &message);
    void ratingsApplied();
    void showcaseReady(const Wrangler::CatalogService::Showcase &showcase);
    void statusChanged();

  private:
    Status statusFor(quint32 sourceMask) const;

    QString m_path;
    CatalogIndex m_index;
    Settings m_settings;
    Matcher::Overrides m_overrides;
    CatalogIndex::BuildOptions m_build;
    int m_generation = 0;
    int m_statusGeneration = 0;
    bool m_rebuilding = false;
    Status m_status;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler
Q_DECLARE_METATYPE(QList<Wrangler::CatalogApp>)

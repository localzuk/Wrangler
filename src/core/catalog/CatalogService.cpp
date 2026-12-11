// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogService.h"
#include "catalog/Ratings.h"

#include "aur/AurRpc.h"
#include "catalog/CatalogCategories.h"
#include "catalog/SnapCatalog.h"

#include <QDateTime>
#include <QFutureWatcher>
#include <QSet>
#include <QtConcurrent>
#include <algorithm>

namespace Wrangler
{
CatalogService::CatalogService(const QString &indexPath, QObject *parent)
    : QObject(parent), m_path(indexPath), m_index(indexPath)
{
    qRegisterMetaType<QList<Wrangler::CatalogApp>>();
}

bool CatalogService::needsBuild() const
{
    return !m_index.exists() || !m_index.schemaCurrent() || m_index.count() == 0;
}

bool CatalogService::rebuildBlocking(QString *error)
{
    return CatalogIndex::rebuild(m_path, m_build, error);
}

void CatalogService::setSettings(const Settings &s)
{
    const bool maskChanged = s.sourceMask != m_settings.sourceMask;
    m_settings = s;
    if (maskChanged && m_status.known) {
        refreshStatus();
    }
}

CatalogService::Status CatalogService::statusBlocking() const
{
    return statusFor(m_settings.sourceMask);
}

CatalogService::Status CatalogService::statusFor(quint32 sourceMask) const
{
    Status st;
    st.known = true;
    st.ready = !needsBuild();
    if (st.ready) {
        st.count = m_index.count();
        st.builtAt = m_index.builtAt();
        st.categories = categoryInfos(sourceMask);
    } else {
        st.builtAt = m_index.exists() ? m_index.builtAt() : QDateTime();
        for (const BrowseCategory &c : browseCategories()) {
            st.categories.append({c.key, c.name, c.icon, 0});
        }
    }
    return st;
}

void CatalogService::refreshStatus()
{
    const int gen = ++m_statusGeneration; // a newer read (after a rebuild, say) wins over an older one
    auto *w = new QFutureWatcher<Status>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, gen] {
        w->deleteLater();
        if (gen == m_statusGeneration) {
            m_status = w->result();
            Q_EMIT statusChanged();
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, mask = m_settings.sourceMask] { return statusFor(mask); })));
}

void CatalogService::rebuild(std::function<void(CatalogIndex::BuildOptions &)> prepare)
{
    if (m_rebuilding) {
        return;
    }
    m_rebuilding = true;
    struct Result {
        bool ok = false;
        QString error;
        CatalogIndex::BuildOptions options;
    };
    auto *w = new QFutureWatcher<Result>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        const Result r = w->result();
        w->deleteLater();
        m_build = r.options;
        m_rebuilding = false;
        m_status.ready = m_status.ready || r.ok; // the counts follow, but the index is there now
        refreshStatus();                         // the counts on the category tiles follow
        Q_EMIT rebuilt(r.ok, r.error);
    });
    // Not tracked: it uses nothing of this object, and quitting should not wait for a rebuild to finish.
    w->setFuture(QtConcurrent::run([path = m_path, opts = m_build, prepare]() mutable {
        if (prepare) {
            prepare(opts);
        }
        Result r;
        r.ok = CatalogIndex::rebuild(path, opts, &r.error);
        if (r.ok) {
            r.error.clear();
        }
        r.options = std::move(opts);
        return r;
    }));
}

QList<CatalogApp> CatalogService::searchBlocking(const QString &text, int maxApps, const BrowseFilter &bf)
{
    // Only the sources switched on in Settings, narrowed by the filter. Licence and rating are judged on whole apps
    // after grouping, so a narrowing filter looks at more hits to have something left to show.
    const quint32 mask = bf.effectiveSources(m_settings.sourceMask);
    QList<CatalogEntry> hits = m_index.search(text, bf.active() ? 800 : 200, mask);

    // The Snap store is only asked about what is not already cached, and only if the user allows it.
    const bool wantSnap = m_settings.allowSnapStore && (mask & (1u << int(Source::Snap))) && text.trimmed().size() >= 2;
    if (wantSnap) {
        QList<CatalogEntry> snaps = m_index.cachedSnaps(text, m_settings.snapCacheSeconds);
        if (snaps.isEmpty()) {
            snaps = snapFind(m_settings.snapSocket, text);
            if (!snaps.isEmpty()) {
                m_index.cacheSnaps(text, snaps);
            }
        }
        QSet<QString> have;
        for (const CatalogEntry &e : std::as_const(hits)) {
            have.insert(e.key());
        }
        for (const CatalogEntry &s : std::as_const(snaps)) {
            if (!have.contains(s.key())) {
                hits.append(s);
            }
        }
    }

    // The AUR, only when switched on. Packages the repositories already have are not offered twice.
    if (m_settings.allowAur && (mask & (1u << int(Source::Aur))) && text.trimmed().size() >= 3) {
        QList<CatalogEntry> aur = m_index.cachedEntries(Source::Aur, text, m_settings.snapCacheSeconds);
        if (aur.isEmpty()) {
            QString err;
            for (const AurPackage &p : aurSearchBlocking(text, &err, m_settings.aurBase)) {
                CatalogEntry e;
                e.ref = {Source::Aur, p.name};
                e.name = p.name;
                e.summary = p.description;
                e.version = p.version;
                e.origin = QStringLiteral("AUR");
                e.publisher = p.orphaned() ? QObject::tr("orphaned") : p.maintainer;
                e.base = p.packageBase;
                e.url = p.pageUrl();
                e.homepage = p.url; // upstream's, as the PKGBUILD states it
                QStringList facts{QObject::tr("%n vote(s)", nullptr, p.votes),
                                  QObject::tr("popularity %1").arg(p.popularity, 0, 'f', 2)};
                if (p.orphaned()) {
                    facts << QObject::tr("orphaned: nobody maintains it");
                }
                if (p.flaggedOutOfDate()) {
                    facts << QObject::tr("flagged out of date");
                }
                e.details = facts.join(QStringLiteral(" · "));
                aur.append(e);
            }
            if (!aur.isEmpty()) {
                m_index.cacheEntries(Source::Aur, text, aur);
            }
        }
        QSet<QString> have;
        for (const CatalogEntry &e : std::as_const(hits)) {
            have.insert(e.key());
        }
        for (const CatalogEntry &a : std::as_const(aur)) {
            if (have.contains(a.key()) || !m_index.find(Source::Native, a.ref.id).ref.id.isEmpty()) {
                continue; // already a repository package: the repository version wins
            }
            hits.append(a);
        }
    }

    // Pull in siblings from other sources that did not match the words themselves (a Flatpak whose summary is in
    // another language, say) so every card shows every way to get the app.
    QSet<QString> have;
    for (const CatalogEntry &e : std::as_const(hits)) {
        have.insert(e.key());
    }
    const qsizetype top = qMin<qsizetype>(hits.size(), 40);
    QList<CatalogEntry> extra;
    for (qsizetype i = 0; i < top; ++i) {
        for (const CatalogEntry &r : m_index.related(hits.at(i))) {
            if (!have.contains(r.key()) && (mask & (1u << int(r.ref.source)))) {
                have.insert(r.key());
                extra.append(r);
            }
        }
    }
    hits += extra;

    QList<CatalogApp> apps = Matcher(Matcher::defaultSnapMap(), m_overrides).group(hits);
    if (bf.active()) {
        QList<CatalogApp> kept;
        for (const CatalogApp &a : std::as_const(apps)) {
            if (bf.passes(a)) {
                kept.append(a);
            }
        }
        apps = kept;
        bf.order(apps, false);
    }
    if (apps.size() > maxApps) {
        apps = apps.mid(0, maxApps);
    }
    return apps;
}

QList<CatalogService::CategoryInfo> CatalogService::categoryInfos() const
{
    return categoryInfos(m_settings.sourceMask);
}

QList<CatalogService::CategoryInfo> CatalogService::categoryInfos(quint32 sourceMask) const
{
    QList<CategoryInfo> out;
    for (const BrowseCategory &c : browseCategories()) {
        CategoryInfo i;
        i.key = c.key;
        i.name = c.name;
        i.icon = c.icon;
        const bool other = c.key == QLatin1String("other");
        i.count = m_index.categoryCount(other ? allBrowseCategoryTags() : c.raw, sourceMask, other);
        out.append(i);
    }
    return out;
}

QList<CatalogApp> CatalogService::browseCategoryBlocking(const QString &key, const QString &filter, int offset,
                                                         int limit, int *total, const BrowseFilter &bf)
{
    if (total) {
        *total = 0;
    }
    const BrowseCategory *c = Wrangler::browseCategory(key);
    if (!c) {
        return {};
    }
    const bool other = key == QLatin1String("other");
    // Everything in the category, not the first slice of it: a page in the middle needs the apps before it to be
    // counted, and one app can be several entries (pacman, Flatpak...) that only grouping turns into one card.
    QList<CatalogApp> apps = Matcher(Matcher::defaultSnapMap(), m_overrides)
                                 .group(m_index.inCategory(other ? allBrowseCategoryTags() : c->raw, filter, 1000000,
                                                           bf.effectiveSources(m_settings.sourceMask), other));
    if (bf.active()) {
        QList<CatalogApp> kept;
        for (const CatalogApp &a : std::as_const(apps)) {
            if (bf.passes(a)) {
                kept.append(a);
            }
        }
        apps = kept;
    }
    bf.order(apps, true);
    if (total) {
        *total = int(apps.size());
    }
    if (offset > 0 || (limit >= 0 && limit < apps.size())) {
        apps = apps.mid(qMax(0, offset), limit);
    }
    return apps;
}

void CatalogService::browseCategory(const QString &key, const QString &filter, int offset, int limit,
                                    const BrowseFilter &bf)
{
    const int gen = ++m_generation; // a search or another category supersedes this one
    struct Page {
        QList<CatalogApp> apps;
        int total = 0;
    };
    auto *w = new QFutureWatcher<Page>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, gen, key, filter] {
        const Page page = w->result();
        w->deleteLater();
        if (gen == m_generation) {
            Q_EMIT categoryFinished(key, filter, page.apps, page.total);
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, key, filter, offset, limit, bf] {
        Page page;
        page.apps = browseCategoryBlocking(key, filter, offset, limit, &page.total, bf);
        return page;
    })));
}

CatalogService::Showcase CatalogService::showcaseBlocking(const QStringList &pickIds, int each) const
{
    // Applications from package sources: games kept by a launcher and AUR recipes have no ratings or release data.
    const quint32 mask = m_settings.sourceMask & ~((1u << int(Source::Game)) | (1u << int(Source::Aur)));
    const QList<CatalogApp> apps = Matcher(Matcher::defaultSnapMap(), m_overrides).group(m_index.desktopApps(mask));
    const BrowseCategory *games = Wrangler::browseCategory(QStringLiteral("games"));
    const qint64 tomorrow = QDateTime::currentSecsSinceEpoch() + 24 * 3600;

    Showcase out;
    QHash<QString, const CatalogApp *> byId;
    QList<CatalogApp> rated, released, ratedGames;
    for (const CatalogApp &a : apps) {
        byId.insert(ratingKey(a.appstreamId), &a);
        if (a.released > 0 && a.released < tomorrow) {
            released.append(a);
        }
        if (a.ratingCount > 0) {
            rated.append(a);
            bool game = false;
            for (const QString &category : a.categories) {
                game = game || (games && games->raw.contains(category));
            }
            if (game) {
                ratedGames.append(a);
            }
        }
    }
    for (const QString &id : pickIds) {
        const CatalogApp *a = byId.value(ratingKey(id));
        if (a && out.picks.size() < each) {
            out.picks.append(*a);
        }
    }
    // A few perfect scores should not beat thousands of very good ones: each app starts with some middling votes.
    auto weighted = [](const CatalogApp &a) { return (a.rating * a.ratingCount + 3.0 * 20) / (a.ratingCount + 20); };
    std::stable_sort(rated.begin(), rated.end(),
                     [](const CatalogApp &a, const CatalogApp &b) { return a.ratingCount > b.ratingCount; });
    std::stable_sort(released.begin(), released.end(),
                     [](const CatalogApp &a, const CatalogApp &b) { return a.released > b.released; });
    std::stable_sort(ratedGames.begin(), ratedGames.end(),
                     [&](const CatalogApp &a, const CatalogApp &b) { return weighted(a) > weighted(b); });
    out.popular = rated.mid(0, each);
    out.recent = released.mid(0, each);
    out.games = ratedGames.mid(0, each);
    return out;
}

void CatalogService::showcase(const QStringList &pickIds, int each)
{
    auto *w = new QFutureWatcher<Showcase>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        w->deleteLater();
        Q_EMIT showcaseReady(w->result());
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, pickIds, each] { return showcaseBlocking(pickIds, each); })));
}

void CatalogService::search(const QString &text, const BrowseFilter &bf)
{
    const int gen = ++m_generation;
    auto *w = new QFutureWatcher<QList<CatalogApp>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, gen, text] {
        const QList<CatalogApp> apps = w->result();
        w->deleteLater();
        if (gen == m_generation) { // a newer search superseded this one
            Q_EMIT searchFinished(text, apps);
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, text, bf] { return searchBlocking(text, 60, bf); })));
}

void CatalogService::applyRatings(const QHash<QString, Rating> &ratings)
{
    auto *w = new QFutureWatcher<void>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        w->deleteLater();
        Q_EMIT ratingsApplied();
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, ratings] { m_index.applyRatings(ratings); })));
}
} // namespace Wrangler

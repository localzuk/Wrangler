// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/InstallController.h"

#include "backends/games/GamesBackend.h"
#include "games/SteamLibrary.h"
#include "model/IconSource.h"
#include "model/SourceReview.h"
#include <QCoreApplication>
#include <memory>

#include "appimage/HubInstallJob.h"
#include "aur/AurRpc.h"
#include "backends/flatpak/FlatpakOps.h"
#include "backends/flatpak/FlatpakPermissions.h"
#include "backends/snap/SnapOps.h"
#include "catalog/HubFeed.h"
#include "catalog/MatchReport.h"
#include "catalog/Ratings.h"
#include "catalog/SteamDescriptions.h"
#include "jobs/KAuthJob.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QtConcurrent>
#include <unistd.h>

namespace Wrangler
{
namespace
{
constexpr qsizetype MaxShownBytes = 256 * 1024;

// How a repository file is remembered for review: its text, or for a binary or very large file, its hash.
QString reviewText(const QByteArray &raw)
{
    if (raw.contains('\0') || raw.size() > MaxShownBytes) {
        return QStringLiteral("binary file, SHA-256 ") +
               QString::fromLatin1(QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex());
    }
    return QString::fromUtf8(raw);
}

// Fetches every reviewed file again; a non-empty answer says what differs (or why it could not be checked).
QString recipeChangedSince(const QString &base, const QMap<QString, QString> &files, const QString &aurBase)
{
    QStringList changed;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        QString err;
        const QByteArray now = aurFetchFileBlocking(base, it.key(), &err, aurBase);
        if (now.isEmpty() && !err.isEmpty() && !it.value().isEmpty()) {
            return QObject::tr("Could not check the recipe on the AUR again (%1). Nothing was built.").arg(err);
        }
        if (QString::fromUtf8(now) != it.value() && reviewText(now) != it.value()) {
            changed << it.key();
        }
    }
    if (changed.isEmpty()) {
        return {};
    }
    return QObject::tr("The recipe on the AUR changed after you reviewed it (%1). Nothing was built: review it again.")
        .arg(changed.join(QStringLiteral(", ")));
}

QVariantMap sandboxFor(const QString &level, const QString &text, const QStringList &permissions = {})
{
    return {
        {QStringLiteral("level"), level}, {QStringLiteral("text"), text}, {QStringLiteral("permissions"), permissions}};
}

QVariantMap node(const QString &id, const QString &label, const QString &sub, const QString &state, int source)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("label"), label},
            {QStringLiteral("sub"), sub},
            {QStringLiteral("state"), state},
            {QStringLiteral("source"), source}};
}

QVariantMap edge(const QString &from, const QString &to)
{
    return {{QStringLiteral("from"), from}, {QStringLiteral("to"), to}};
}

QVariantMap item(const QString &name, const QString &version, const QString &kind, qint64 size, qint64 download,
                 const QString &state, const QString &old = {})
{
    return {{QStringLiteral("name"), name},         {QStringLiteral("version"), version},
            {QStringLiteral("kind"), kind},         {QStringLiteral("size"), size},
            {QStringLiteral("download"), download}, {QStringLiteral("state"), state},
            {QStringLiteral("oldVersion"), old}};
}

QString friendlyFlatpakName(const QString &ref)
{
    return ref.section(QLatin1Char('/'), 1, 1);
}
} // namespace

InstallController::InstallController(CatalogService *catalog, ItemListModel *inventory, JobQueue *queue,
                                     const Executors &executors, RemovalController *removal, Preferences *prefs,
                                     const AppImagePaths &appImagePaths, QObject *parent)
    : QObject(parent), m_catalog(catalog), m_inventory(inventory), m_queue(queue), m_exec(executors),
      m_removal(removal), m_prefs(prefs), m_graph(new PlanGraphModel(this)), m_appImagePaths(appImagePaths)
{
    m_hubCache = QFileInfo(appImagePaths.cacheFile).absolutePath() + QStringLiteral("/hub.json");
    m_ratingsCache = QFileInfo(appImagePaths.cacheFile).absolutePath() + QStringLiteral("/ratings.json");
    m_reviewDir = QFileInfo(appImagePaths.cacheFile).absolutePath() + QStringLiteral("/aur-reviewed");
    m_picksCache = QFileInfo(appImagePaths.cacheFile).absolutePath() + QStringLiteral("/featured.json");
    m_suggestionsWereOn = prefs->showSuggestions();
    connect(m_catalog, &CatalogService::showcaseReady, this,
            [this](const CatalogService::Showcase &s) { applyShowcase(s); });
    connect(m_catalog, &CatalogService::statusChanged, this, [this] {
        Q_EMIT indexChanged();
        if (m_showcasePending) {
            refreshShowcase();
        }
    });
    m_catalog->refreshStatus();
    connect(m_catalog, &CatalogService::rebuilt, this, [this] { refreshShowcase(); });
    connect(m_catalog, &CatalogService::ratingsApplied, this, [this] { refreshShowcase(); });
    m_descriptions = new SteamDescriptions(
        QFileInfo(appImagePaths.cacheFile).absolutePath() + QStringLiteral("/steam-descriptions.json"), this);
    connect(m_descriptions, &SteamDescriptions::ready, this, &InstallController::descriptionReady);
    connect(m_catalog, &CatalogService::searchFinished, this,
            [this](const QString &text, const QList<CatalogApp> &apps) { applySearch(text, apps); });
    connect(m_catalog, &CatalogService::categoryFinished, this,
            [this](const QString &key, const QString &filter, const QList<CatalogApp> &apps, int total) {
                m_categoryTotal = total;
                applyCategory(key, filter, apps);
            });
    connect(m_catalog, &CatalogService::rebuilt, this, [this](bool ok, const QString &msg) {
        m_building = false;
        Q_EMIT indexChanged();
        if (!ok) {
            Q_EMIT notice(tr("Could not build the catalogue: %1").arg(msg));
        } else {
            if (!m_query.isEmpty()) {
                search(m_query);
            }
            refreshRatings();
        }
    });
    connect(m_catalog, &CatalogService::ratingsApplied, this, [this] {
        Q_EMIT ratingsChanged();
        if (!m_catKey.isEmpty()) {
            requestPage(m_catKey, m_catFilter, m_page); // the stars on the cards are new
        } else if (m_query.size() >= 2) {
            search(m_query);
        }
    });
    // Preferences change what is searched and how matches are drawn.
    m_steamWasOn = m_prefs->steamLibrary();
    connect(m_prefs, &Preferences::changed, this, [this] {
        CatalogService::Settings st = m_catalog->settings();
        st.allowSnapStore = m_prefs->allowSnapStore();
        st.allowAur = m_prefs->includeAur();
        st.sourceMask = m_prefs->sourceMask();
        m_catalog->setSettings(st);
        m_catalog->setOverrides(m_prefs->matchOverrides());
        if (!m_prefs->steamLibrary() || !m_prefs->steamStore()) {
            m_descriptions->clearQueue();
        }
        if (m_steamWasOn != m_prefs->steamLibrary()) {
            m_steamWasOn = m_prefs->steamLibrary();
            if (m_gamePaths) {
                rebuildIndex();
            }
        }
        if (m_suggestionsWereOn != m_prefs->showSuggestions()) {
            m_suggestionsWereOn = m_prefs->showSuggestions();
            refreshShowcase();
        }
        if (m_ratingsWereOn != m_prefs->showRatings()) {
            m_ratingsWereOn = m_prefs->showRatings();
            if (m_ratingsWereOn) {
                refreshRatings(true);
            } else {
                m_catalog->applyRatings({}); // switched off: the stars go, and nothing is asked of ODRS any more
                m_filter.minRating = 0;
                if (m_filter.sort == BrowseFilter::Rating || m_filter.sort == BrowseFilter::Reviews) {
                    m_filter.sort = BrowseFilter::Default;
                }
                Q_EMIT filterChanged();
            }
            Q_EMIT ratingsChanged();
        }
    });
    Q_EMIT m_prefs->changed();
}

bool InstallController::helperInstalled() const
{
    return m_exec.mode() != Executors::Real || KAuthJob::helperInstalled();
}

bool InstallController::indexReady() const
{
    return m_catalog->status().ready;
}

bool InstallController::indexKnown() const
{
    return m_catalog->status().known;
}

QString InstallController::indexInfo() const
{
    if (m_building) {
        return tr("Building the catalogue…");
    }
    const CatalogService::Status st = m_catalog->status();
    if (!st.known) {
        return tr("Reading the catalogue…");
    }
    if (!st.builtAt.isValid()) {
        return tr("The catalogue has not been built yet");
    }
    return tr("%1 listings, updated %2").arg(st.count).arg(QLocale().toString(st.builtAt, QLocale::ShortFormat));
}

void InstallController::setNativeContext(const Alpm::Context &ctx)
{
    m_hasNativeOverride = true;
    m_nativeOverride = ctx;
}

Alpm::Context InstallController::nativeContext() const
{
    if (m_hasNativeOverride) {
        return m_nativeOverride;
    }
    static QMutex mutex;
    static Alpm::Context cached;
    static bool loaded = false;
    QMutexLocker lock(&mutex);
    if (!loaded) {
        loaded = Alpm::loadFromPacmanConf(cached);
    }
    return cached;
}

// ---------------------------------------------------------------- index

namespace
{
QList<CatalogEntry> steamCatalogue(const GamePaths &paths)
{
    QList<CatalogEntry> out;
    for (const SteamGame &g : steamLibrary(paths)) {
        CatalogEntry e;
        e.ref = {Source::Game, g.appid};
        e.name = g.name;
        e.summary = steamPlainText(g.description); // empty: the card asks the store, if allowed
        if (!g.oslist.isEmpty() && !g.oslist.contains(QLatin1String("linux"))) {
            e.details = InstallController::tr("Windows game: runs on Linux only through Proton");
        }
        e.origin = g.flatpak ? QStringLiteral("Steam (Flatpak)")
                   : g.snap  ? QStringLiteral("Steam (Snap)")
                             : QStringLiteral("Steam");
        e.base = g.flatpak ? QStringLiteral("flatpak") : g.snap ? QStringLiteral("snap") : QString();
        e.categories = {QStringLiteral("Game")};
        e.keywords = QStringLiteral("steam");
        e.icon = g.icon.isEmpty() ? QString() : IconSource::fileUrl(g.icon);
        e.hasAppData = true;
        out.append(e);
    }
    return out;
}

// The name on a listing's badge. The only games listed to install are Steam's, so they say so.
QString listingSourceName(Source s)
{
    return s == Source::Game ? QStringLiteral("Steam") : sourceName(s);
}
} // namespace

void InstallController::ensureIndex()
{
    // Whether the index is out of date takes database and file reads, so it is worked out on a worker thread.
    const QString policy = m_prefs->refreshPolicy();
    const std::optional<GamePaths> gamePaths = m_gamePaths;
    const CatalogIndex *index = &m_catalog->index();
    const CatalogService *catalog = m_catalog;
    auto *w = new QFutureWatcher<bool>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        w->deleteLater();
        if (w->result()) {
            rebuildIndex();
        } else {
            refreshRatings();
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([policy, gamePaths, index, catalog] {
        const QDateTime built = index->builtAt();
        bool stale = catalog->needsBuild() || !built.isValid();
        if (!stale && policy == QLatin1String("launch")) {
            stale = true;
        } else if (!stale && policy == QLatin1String("daily")) {
            stale = built.secsTo(QDateTime::currentDateTime()) > 24 * 3600;
        }
        // So is one built before Steam last added games to its library cache.
        if (!stale && gamePaths && policy != QLatin1String("manual")) {
            for (const SteamRoot &r : steamRoots(*gamePaths)) {
                const QFileInfo cache(r.dir + QStringLiteral("/appcache/librarycache"));
                stale = stale || (cache.exists() && cache.lastModified() > built);
            }
        }
        // A package database refreshed since the index was built makes the index wrong, whatever the policy says.
        if (!stale && policy != QLatin1String("manual")) {
            const QFileInfoList dbs =
                QDir(QStringLiteral("/var/lib/pacman/sync")).entryInfoList({QStringLiteral("*.db")}, QDir::Files);
            for (const QFileInfo &fi : dbs) {
                stale = stale || fi.lastModified() > built;
            }
        }
        return stale;
    })));
}

void InstallController::refreshRatings(bool force)
{
    if (!m_prefs->showRatings() || m_fetchingRatings || m_building) {
        return;
    }
    const QDateTime have = ratingsCacheTime(m_ratingsCache);
    if (!force && have.isValid() && have.secsTo(QDateTime::currentDateTime()) < 7 * 24 * 3600) {
        return;
    }
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    m_fetchingRatings = true;
    QNetworkRequest req(QUrl(m_odrsBase + QStringLiteral("/ratings")));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setTransferTimeout(60000);
    QNetworkReply *r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        m_fetchingRatings = false;
        if (r->error() != QNetworkReply::NoError) {
            return; // quietly: stars are a bonus, and the next start tries again
        }
        // Half a megabyte of JSON: parsed and saved on a worker thread.
        auto *w = new QFutureWatcher<QHash<QString, Rating>>(this);
        connect(w, &QFutureWatcherBase::finished, this, [this, w] {
            w->deleteLater();
            const QHash<QString, Rating> ratings = w->result();
            if (!ratings.isEmpty() && m_prefs->showRatings()) {
                m_catalog->applyRatings(ratings);
            }
        });
        w->setFuture(m_work.track(QtConcurrent::run([body = r->readAll(), cache = m_ratingsCache] {
            const QHash<QString, Rating> ratings = parseRatings(body);
            if (!ratings.isEmpty()) {
                saveRatingsCache(cache, ratings);
            }
            return ratings;
        })));
    });
}

void InstallController::wantDescription(const QString &appid)
{
    if (m_prefs->steamLibrary() && m_prefs->steamStore()) {
        m_descriptions->want(appid);
    }
}

void InstallController::loadReviews(const QString &appKey)
{
    if (!m_prefs->showRatings()) {
        Q_EMIT reviewsReady(appKey, {{QStringLiteral("disabled"), true}});
        return;
    }
    const auto app = m_apps.constFind(appKey);
    const QString id = app == m_apps.constEnd() ? QString() : app->appstreamId;
    if (id.isEmpty()) {
        Q_EMIT reviewsReady(appKey, {{QStringLiteral("none"), true}}); // nothing to look it up by
        return;
    }
    const auto cached = m_reviews.constFind(id);
    if (cached != m_reviews.constEnd()) {
        Q_EMIT reviewsReady(appKey, *cached);
        return;
    }
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    struct Answer {
        QList<Review> reviews;
        QByteArray breakdown;
        QString error;
        int pending = 2;
    };
    auto answer = std::make_shared<Answer>();
    auto finish = [this, appKey, id, answer] {
        if (--answer->pending > 0) {
            return;
        }
        QVariantMap data;
        if (!answer->error.isEmpty() && answer->reviews.isEmpty() && answer->breakdown.isEmpty()) {
            data.insert(QStringLiteral("error"), answer->error);
        } else {
            data = reviewsToVariant(answer->reviews, answer->breakdown);
            m_reviews.insert(id, data);
        }
        Q_EMIT reviewsReady(appKey, data);
    };
    auto request = [this](const QString &path) {
        QNetworkRequest req(QUrl(m_odrsBase + path));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
        req.setTransferTimeout(20000);
        return req;
    };
    QNetworkReply *ratings =
        m_net->get(request(QStringLiteral("/ratings/") + QString::fromLatin1(QUrl::toPercentEncoding(id))));
    connect(ratings, &QNetworkReply::finished, this, [ratings, answer, finish] {
        ratings->deleteLater();
        if (ratings->error() == QNetworkReply::NoError) {
            answer->breakdown = ratings->readAll();
        } else {
            answer->error = ratings->errorString();
        }
        finish();
    });
    QNetworkRequest post = request(QStringLiteral("/fetch"));
    post.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *fetch = m_net->post(post, reviewsRequestBody(id, QLocale().name(), 20));
    connect(fetch, &QNetworkReply::finished, this, [fetch, answer, finish] {
        fetch->deleteLater();
        if (fetch->error() == QNetworkReply::NoError) {
            answer->reviews = parseReviews(fetch->readAll());
        } else {
            answer->error = fetch->errorString();
        }
        finish();
    });
}

void InstallController::setFilter(int sources, const QString &license, double minRating, int sort)
{
    BrowseFilter f;
    f.sources = quint32(qMax(0, sources));
    f.license = license;
    f.minRating = m_prefs->showRatings() ? qBound(0.0, minRating, 5.0) : 0.0;
    f.sort = BrowseFilter::Sort(qBound(0, sort, int(BrowseFilter::NameReversed)));
    if (!m_prefs->showRatings() && (f.sort == BrowseFilter::Rating || f.sort == BrowseFilter::Reviews)) {
        f.sort = BrowseFilter::Default;
    }
    const bool same = f.sources == m_filter.sources && f.license == m_filter.license &&
                      qFuzzyCompare(f.minRating + 1, m_filter.minRating + 1) && f.sort == m_filter.sort;
    m_filter = f;
    Q_EMIT filterChanged();
    if (same) {
        return;
    }
    if (!m_catKey.isEmpty()) {
        requestPage(m_catKey, m_catFilter, 0);
    } else if (m_query.size() >= 2) {
        search(m_query);
    }
}

QVariantList InstallController::licenseFamilies() const
{
    QVariantList out;
    for (const LicenseFamily &f : licenseFamilyList()) {
        out.append(QVariantMap{{QStringLiteral("key"), f.key}, {QStringLiteral("name"), f.name}});
    }
    return out;
}

void InstallController::rebuildIndex()
{
    if (m_building) {
        return;
    }
    m_building = true;
    // The caches and the Steam library are read on the worker thread that builds the index.
    const bool ratings = m_prefs->showRatings(), hub = m_prefs->appImageHub();
    const std::optional<GamePaths> games =
        m_gamePaths && m_prefs->steamLibrary() ? m_gamePaths : std::optional<GamePaths>();
    Q_EMIT indexChanged();
    m_catalog->rebuild(
        [ratings, hub, games, ratingsCache = m_ratingsCache, hubCache = m_hubCache](CatalogIndex::BuildOptions &opts) {
            opts.extra.clear();
            opts.ratings = ratings ? loadRatingsCache(ratingsCache) : QHash<QString, Rating>();
            if (hub) {
                opts.extra = loadHubCache(hubCache);
            }
            if (games) {
                opts.extra += steamCatalogue(*games);
            }
        });
}

void InstallController::updateCommunityCatalogue()
{
    if (!m_prefs->appImageHub()) {
        Q_EMIT notice(tr("The community catalogue is switched off in Settings."));
        return;
    }
    auto *net = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(QStringLiteral("https://appimage.github.io/feed.json")));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setTransferTimeout(30000);
    QNetworkReply *r = net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, net] {
        r->deleteLater();
        net->deleteLater();
        if (r->error() != QNetworkReply::NoError) {
            Q_EMIT notice(tr("Could not fetch the community catalogue: %1").arg(r->errorString()));
            return;
        }
        const QList<CatalogEntry> entries = parseHubFeed(r->readAll());
        if (entries.isEmpty() || !saveHubCache(m_hubCache, entries)) {
            Q_EMIT notice(tr("The community catalogue answer could not be used."));
            return;
        }
        Q_EMIT notice(tr("Fetched %1 community AppImages (unverified).").arg(entries.size()));
        rebuildIndex();
    });
}

// ---------------------------------------------------------------- search

QVariantList InstallController::categories() const
{
    QVariantList out;
    for (const CatalogService::CategoryInfo &c : m_catalog->status().categories) { // read off the UI thread
        out.append(QVariantMap{
            {QStringLiteral("key"), c.key},
            {QStringLiteral("name"), QCoreApplication::translate("BrowseCategory", c.name.toUtf8().constData())},
            {QStringLiteral("icon"), c.icon},
            {QStringLiteral("count"), c.count}});
    }
    return out;
}

void InstallController::browseCategory(const QString &key, const QString &filter)
{
    requestPage(key, filter, 0);
}

void InstallController::requestPage(const QString &key, const QString &filter, int page)
{
    m_catKey = key;
    m_catFilter = filter;
    m_page = qMax(0, page);
    m_searching = true;
    Q_EMIT searchingChanged();
    m_catalog->browseCategory(key, filter, m_page * pageSize(), pageSize(), m_filter);
}

void InstallController::goToPage(int page)
{
    if (m_catKey.isEmpty()) {
        return;
    }
    const int last = qMax(0, pageCount() - 1);
    requestPage(m_catKey, m_catFilter, qBound(0, page, last));
}

void InstallController::setPageSize(int size)
{
    const int before = pageSize();
    m_prefs->setBrowsePageSize(size);
    if (!m_catKey.isEmpty() && pageSize() != before) {
        requestPage(m_catKey, m_catFilter, (m_page * before) / pageSize()); // the first app on screen stays on screen
    }
}

void InstallController::search(const QString &text)
{
    m_category.clear();
    m_catKey.clear();
    m_categoryTotal = 0;
    m_page = 0;
    m_query = text.trimmed();
    if (m_query.size() < 2) {
        m_results.clear();
        m_members.clear();
        m_apps.clear();
        m_searching = false;
        Q_EMIT searchingChanged();
        Q_EMIT resultsChanged();
        return;
    }
    m_searching = true;
    Q_EMIT searchingChanged();
    m_catalog->search(m_query, m_filter);
}

QString InstallController::installedKeyFor(const CatalogEntry &e) const
{
    const auto graph = m_inventory->graph();
    if (!graph) {
        return {};
    }
    // One pass over the installed items per inventory, not one per lookup: a page of results asks thousands of times.
    if (graph != m_installedGraph) {
        m_installedGraph = graph;
        m_installedIndex = InstalledLookup::build(*graph);
    }
    return InstalledLookup::find(m_installedIndex, e);
}

QVariantMap InstallController::appMap(const CatalogApp &app) const
{
    const QList<Source> order = m_prefs->orderFor(app.categories);
    QVariantList members;
    QString recommended;
    bool anyInstalled = false;
    for (Source s : order) {
        if (!recommended.isEmpty()) {
            break;
        }
        for (const CatalogEntry &e : app.members) {
            const Source src = e.ref.source == Source::Aur ? Source::Native : e.ref.source;
            if (src == s && installedKeyFor(e).isEmpty()) {
                recommended = e.key();
                break;
            }
        }
    }
    // The version of whichever member is installed, to tell the user when another format has a newer one.
    QString installedVersion;
    QString installedSourceName;
    for (const CatalogEntry &e : app.members) {
        const QString k = installedKeyFor(e);
        if (!k.isEmpty()) {
            installedVersion = m_inventory->details(k).value(QStringLiteral("version")).toString();
            installedSourceName = sourceName(e.ref.source);
            break;
        }
    }
    QString newerSource;
    QString newerVersion;
    for (const CatalogEntry &e : app.members) {
        const QString installedKey = installedKeyFor(e);
        anyInstalled = anyInstalled || !installedKey.isEmpty();
        // The installed copy of this very member has a newer version waiting (an AUR update, say).
        const QString ownVersion = installedKey.isEmpty()
                                       ? QString()
                                       : m_inventory->details(installedKey).value(QStringLiteral("version")).toString();
        const bool updateAvailable = e.ref.source == Source::Aur && !ownVersion.isEmpty() && !e.version.isEmpty() &&
                                     Alpm::versionCompare(ownVersion, e.version) < 0;
        const bool newer = installedKey.isEmpty() && !installedVersion.isEmpty() && !e.version.isEmpty() &&
                           Alpm::versionCompare(installedVersion, e.version) < 0;
        if (newer && (newerVersion.isEmpty() || Alpm::versionCompare(newerVersion, e.version) < 0)) {
            newerSource = sourceName(e.ref.source);
            newerVersion = e.version;
        }
        members.append(
            QVariantMap{{QStringLiteral("key"), e.key()},
                        {QStringLiteral("source"), int(e.ref.source)},
                        {QStringLiteral("sourceName"), listingSourceName(e.ref.source)},
                        {QStringLiteral("ref"), e.ref.id},
                        {QStringLiteral("name"), e.name},
                        {QStringLiteral("version"), e.version},
                        {QStringLiteral("origin"), e.origin},
                        {QStringLiteral("downloadSize"), e.downloadSize},
                        {QStringLiteral("installed"), !installedKey.isEmpty()},
                        {QStringLiteral("newerThanInstalled"), newer},
                        {QStringLiteral("updateAvailable"), updateAvailable},
                        {QStringLiteral("installedVersion"), ownVersion},
                        {QStringLiteral("installedKey"), installedKey},
                        {QStringLiteral("confidence"), app.confidence.value(e.key(), 1.0)},
                        {QStringLiteral("recommended"), e.key() == recommended},
                        {QStringLiteral("unverified"), e.ref.source == Source::AppImage || e.ref.source == Source::Aur},
                        {QStringLiteral("needsReview"), e.ref.source == Source::Aur},
                        {QStringLiteral("details"), e.details},
                        // For a game: which copy of the launcher has it ("", "flatpak" or "snap").
                        {QStringLiteral("variant"), e.ref.source == Source::Game ? e.base : QString()}});
    }
    // A game on its own card: its description may still have to come from the store.
    QString summary = app.summary, steamId, note, protonAppId;
    if (app.members.size() == 1 && app.members.first().ref.source == Source::Game) {
        note = app.members.first().details;
        // The note is only there for a game Steam lists without a Linux version: worth a ProtonDB rating.
        if (!note.isEmpty()) {
            protonAppId = app.members.first().ref.id;
        }
        if (summary.isEmpty()) {
            steamId = app.members.first().ref.id;
            summary = m_prefs->steamStore() ? m_descriptions->text(steamId) : QString();
            if (summary.isEmpty()) {
                summary = tr("Steam game");
            }
        }
    }
    return {{QStringLiteral("key"), app.key},
            {QStringLiteral("name"), app.name},
            {QStringLiteral("summary"), summary},
            {QStringLiteral("note"), note},
            {QStringLiteral("steamId"), steamId},
            {QStringLiteral("protonAppId"), protonAppId},
            {QStringLiteral("icon"), app.icon},
            {QStringLiteral("publisher"), app.publisher},
            {QStringLiteral("categories"), app.categories},
            {QStringLiteral("license"), licenseLabel(app.license)},
            {QStringLiteral("rating"), app.rating},
            {QStringLiteral("ratingCount"), app.ratingCount},
            {QStringLiteral("hasReviews"), !app.appstreamId.isEmpty()},
            {QStringLiteral("appstreamId"), app.appstreamId}, // for the install window's screenshots and links
            {QStringLiteral("size"), app.size},
            {QStringLiteral("uncertain"), app.uncertain()},
            {QStringLiteral("installed"), anyInstalled},
            {QStringLiteral("installedVersion"), installedVersion},
            {QStringLiteral("installedSourceName"), installedSourceName},
            {QStringLiteral("newerElsewhere"), !newerVersion.isEmpty()},
            {QStringLiteral("newerSourceName"), newerSource},
            {QStringLiteral("newerVersion"), newerVersion},
            {QStringLiteral("members"), members}};
}

void InstallController::applyCategory(const QString &key, const QString &filter, const QList<CatalogApp> &apps)
{
    applySearch(filter, apps);
    m_category = key; // applySearch clears it; a category view is "this category, narrowed by the filter"
    Q_EMIT resultsChanged();
}

void InstallController::applySearch(const QString &text, const QList<CatalogApp> &apps)
{
    m_searching = false;
    m_category.clear();
    m_query = text;
    m_results.clear();
    m_members.clear();
    m_apps.clear();
    m_memberApp.clear();
    for (const CatalogApp &a : std::as_const(m_showcaseApps)) {
        registerApp(a); // the suggestions stay openable whatever is searched for
    }
    for (const CatalogApp &a : apps) {
        registerApp(a);
        m_results.append(appMap(a));
    }
    Q_EMIT searchingChanged();
    Q_EMIT resultsChanged();
}

void InstallController::registerApp(const CatalogApp &app)
{
    m_apps.insert(app.key, app);
    for (const CatalogEntry &e : app.members) {
        m_members.insert(e.key(), e);
        m_memberApp.insert(e.key(), app.key);
    }
}

// ---------------------------------------------------------------- suggestions

void InstallController::refreshShowcase()
{
    if (m_prefs->showSuggestions() && !m_catalog->status().known) {
        m_showcasePending = true; // asked again once the index has been looked at
        return;
    }
    m_showcasePending = false;
    if (!m_prefs->showSuggestions() || !m_catalog->status().ready) {
        if (!m_showcase.isEmpty()) {
            m_showcase.clear();
            m_showcaseApps.clear();
            Q_EMIT showcaseChanged();
        }
        return;
    }
    QStringList picks;
    QFile f(m_picksCache);
    if (f.open(QIODevice::ReadOnly)) {
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
            picks << v.toString().remove(QStringLiteral("appstream://"));
        }
    }
    const QFileInfo cached(m_picksCache);
    if (!cached.exists() || cached.lastModified().secsTo(QDateTime::currentDateTime()) > 7 * 24 * 3600) {
        fetchPicks();
    }
    m_catalog->showcase(picks, 12);
}

void InstallController::fetchPicks()
{
    if (m_fetchingPicks || m_picksUrl.isEmpty()) {
        return;
    }
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    m_fetchingPicks = true;
    QNetworkRequest req{QUrl(m_picksUrl)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setTransferTimeout(30000);
    QNetworkReply *r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        m_fetchingPicks = false;
        const QByteArray body = r->error() == QNetworkReply::NoError ? r->read(1024 * 1024) : QByteArray();
        if (!QJsonDocument::fromJson(body).isArray()) {
            return; // quietly: the other sections do not need it, and the next visit tries again
        }
        QDir().mkpath(QFileInfo(m_picksCache).absolutePath());
        QSaveFile out(m_picksCache);
        if (out.open(QIODevice::WriteOnly) && out.write(body) == body.size() && out.commit()) {
            refreshShowcase();
        }
    });
}

void InstallController::applyShowcase(const CatalogService::Showcase &s)
{
    m_showcase.clear();
    m_showcaseApps.clear();
    auto add = [this](const QString &key, const QString &title, const QList<CatalogApp> &apps) {
        if (apps.isEmpty() || !m_prefs->showSuggestions()) {
            return;
        }
        QVariantList maps;
        for (const CatalogApp &a : apps) {
            registerApp(a);
            m_showcaseApps.append(a);
            maps.append(appMap(a));
        }
        m_showcase.append(QVariantMap{
            {QStringLiteral("key"), key}, {QStringLiteral("title"), title}, {QStringLiteral("apps"), maps}});
    };
    add(QStringLiteral("picks"), tr("Editors' choice"), s.picks);
    if (m_prefs->showRatings()) {
        add(QStringLiteral("popular"), tr("Most popular"), s.popular);
    }
    add(QStringLiteral("recent"), tr("Recently released and updated"), s.recent);
    if (m_prefs->showRatings()) {
        add(QStringLiteral("games"), tr("Highest rated games"), s.games);
    }
    Q_EMIT showcaseChanged();
}

QString InstallController::appKeyOf(const QString &memberKey) const
{
    return m_memberApp.value(memberKey);
}

// ---------------------------------------------------------------- plans

InstallController::PlanBundle InstallController::computePlan(const CatalogEntry &e) const
{
    PlanBundle b;
    QVariantMap &m = b.map;
    m[QStringLiteral("source")] = int(e.ref.source);
    m[QStringLiteral("sourceName")] = listingSourceName(e.ref.source);
    m[QStringLiteral("key")] = e.key();
    m[QStringLiteral("name")] = e.name;
    QVariantList items;
    QVariantList nodes, edges;
    QStringList warnings;

    switch (e.ref.source) {
    case Source::Native: {
        const Alpm::Context ctx = nativeContext();
        // Always with the system upgrade: that is what installing means on Arch, and what the install will do.
        const Alpm::Plan p = Alpm::planInstall(ctx, {e.ref.id}, Alpm::SystemUpgrade::Yes);
        m[QStringLiteral("ok")] = p.ok;
        m[QStringLiteral("error")] = p.error;
        if (!p.ok) {
            break;
        }
        for (const auto &c : p.install) {
            items.append(item(c.name, c.version, QStringLiteral("package"), c.installedSize, c.downloadSize,
                              QStringLiteral("new")));
            nodes.append(node(c.name, c.name, c.version,
                              c.name == e.ref.id ? QStringLiteral("target") : QStringLiteral("new"),
                              int(Source::Native)));
        }
        for (const auto &c : p.upgrade) {
            items.append(item(c.name, c.version, QStringLiteral("package"), c.installedSize, c.downloadSize,
                              QStringLiteral("upgrade"), c.oldVersion));
            nodes.append(node(c.name, c.name, c.oldVersion + QStringLiteral(" → ") + c.version,
                              QStringLiteral("upgrade"), int(Source::Native)));
        }
        QSet<QString> shownInstalled;
        for (const auto &c : p.install + p.upgrade) {
            for (const QString &n : c.needs) {
                edges.append(edge(c.name, n));
            }
            for (const QString &n : c.needsInstalled) {
                if (!shownInstalled.contains(n) && shownInstalled.size() < 12) {
                    shownInstalled.insert(n);
                    nodes.append(node(n, n, QString(), QStringLiteral("installed"), int(Source::Native)));
                }
                if (shownInstalled.contains(n)) {
                    edges.append(edge(c.name, n));
                }
            }
        }
        m[QStringLiteral("newCount")] = int(p.install.size());
        m[QStringLiteral("upgradeCount")] = int(p.upgrade.size());
        m[QStringLiteral("downloadBytes")] = p.downloadBytes;
        m[QStringLiteral("deltaBytes")] = p.installDeltaBytes;
        m[QStringLiteral("systemUpgrade")] = p.systemUpgrade;
        warnings = p.warnings;
        if (p.systemUpgrade) {
            warnings.prepend(tr("Your system is behind the package lists, so Arch requires updating it together with "
                                "this install (%1 packages are upgraded).")
                                 .arg(p.upgrade.size()));
        }
        m[QStringLiteral("sandbox")] =
            sandboxFor(QStringLiteral("none"), tr("Not sandboxed: it runs with the same access as you."));
        m[QStringLiteral("commands")] = QStringList{QStringLiteral("pacman -Syu --needed -- %1").arg(e.ref.id)};
        m[QStringLiteral("needsHelper")] = !helperInstalled();
        b.expected = p.names();
        break;
    }
    case Source::Flatpak: {
        b.remote = e.origin.isEmpty() ? QStringLiteral("flathub") : e.origin;
        b.installation = FlatpakOps::installationForRemote(b.remote);
        b.ref = e.ref.id;
        const FlatpakOps::FlatpakPlan p = FlatpakOps::planInstall(b.installation, b.remote, b.ref);
        m[QStringLiteral("ok")] = p.ok;
        m[QStringLiteral("error")] = p.error;
        if (!p.ok) {
            break;
        }
        int newCount = 0, upgradeCount = 0;
        for (const auto &o : p.operations) {
            const bool target = o.ref == e.ref.id;
            const QString state = o.type == QLatin1String("update") ? QStringLiteral("upgrade") : QStringLiteral("new");
            newCount += o.type == QLatin1String("install");
            upgradeCount += o.type == QLatin1String("update");
            items.append(item(friendlyFlatpakName(o.ref), o.ref.section(QLatin1Char('/'), 3, 3),
                              o.kind == QLatin1String("app") ? QStringLiteral("app") : QStringLiteral("runtime"),
                              o.installedSize, o.downloadSize, state));
            nodes.append(node(o.ref, friendlyFlatpakName(o.ref), o.ref.section(QLatin1Char('/'), 3, 3),
                              target ? QStringLiteral("target") : state, int(Source::Flatpak)));
        }
        for (const auto &o : p.operations) {
            if (o.ref != e.ref.id) {
                edges.append(edge(e.ref.id, o.ref)); // the app needs every runtime and extension in the transaction
            }
        }
        m[QStringLiteral("newCount")] = newCount;
        m[QStringLiteral("upgradeCount")] = upgradeCount;
        m[QStringLiteral("downloadBytes")] = p.downloadBytes;
        m[QStringLiteral("deltaBytes")] = p.installDeltaBytes;
        const QStringList &perms = p.permissions;
        const bool broad = perms.join(QLatin1Char(' ')).contains(QStringLiteral("whole")) ||
                           perms.join(QLatin1Char(' ')).contains(QStringLiteral("All devices"));
        QVariantMap sandbox = sandboxFor(
            broad ? QStringLiteral("partial") : QStringLiteral("sandboxed"),
            broad ? tr("Sandboxed, but with broad access.") : tr("Sandboxed: it only gets what is listed."), perms);
        // The same, one line each with an icon and what it means, like the detail page shows for installed apps.
        sandbox.insert(QStringLiteral("entries"),
                       FlatpakPermissions::toVariant(FlatpakPermissions::describe(p.metadata)));
        m[QStringLiteral("sandbox")] = sandbox;
        warnings = p.warnings;
        m[QStringLiteral("commands")] = QStringList{FlatpakOps::installCommandLine(b.installation, b.remote, b.ref)};
        break;
    }
    case Source::Snap: {
        const SnapOps::SnapPlan p = SnapOps::planInstall(m_snapSocket, e.ref.id);
        m[QStringLiteral("ok")] = p.ok;
        m[QStringLiteral("error")] = p.error;
        if (!p.ok) {
            break;
        }
        for (const auto &part : p.parts) {
            const bool target = part.name == e.ref.id;
            items.append(item(part.name, part.version, part.kind, 0, part.downloadSize, QStringLiteral("new")));
            nodes.append(node(part.name, part.name, part.version,
                              target ? QStringLiteral("target") : QStringLiteral("new"), int(Source::Snap)));
            if (!target) {
                edges.append(edge(e.ref.id, part.name));
            }
        }
        m[QStringLiteral("newCount")] = int(p.parts.size());
        m[QStringLiteral("upgradeCount")] = 0;
        m[QStringLiteral("downloadBytes")] = p.downloadBytes;
        m[QStringLiteral("deltaBytes")] =
            p.downloadBytes; // the store gives download sizes only; installed size is close to it (squashfs)
        b.channel = p.parts.isEmpty() || p.parts.first().channel.isEmpty() ? QStringLiteral("latest/stable")
                                                                           : p.parts.first().channel;
        if (!b.channel.contains(QLatin1Char('/'))) {
            b.channel = QStringLiteral("latest/") + b.channel;
        }
        b.classic = p.confinement == QLatin1String("classic");
        m[QStringLiteral("sandbox")] =
            b.classic
                ? sandboxFor(QStringLiteral("none"), tr("Not sandboxed (classic confinement)."))
                : (p.confinement == QLatin1String("devmode")
                       ? sandboxFor(QStringLiteral("partial"), tr("Developer mode: the sandbox only logs violations."))
                       : sandboxFor(QStringLiteral("sandboxed"), tr("Sandboxed by snap confinement.")));
        m[QStringLiteral("classic")] = b.classic;
        warnings = p.warnings;
        m[QStringLiteral("commands")] = SnapOps::installCommandLines(e.ref.id, b.channel, b.classic);
        break;
    }
    case Source::Aur: {
        const QString base = e.base.isEmpty() ? e.ref.id : e.base;
        QString err;
        const QByteArray pkgbuild = aurFetchFileBlocking(base, QStringLiteral("PKGBUILD"), &err, m_aurBase);
        m[QStringLiteral("ok")] = !pkgbuild.isEmpty();
        m[QStringLiteral("error")] =
            pkgbuild.isEmpty() ? (err.isEmpty() ? tr("The AUR has no recipe for %1.").arg(e.ref.id) : err) : QString();
        if (pkgbuild.isEmpty()) {
            break;
        }
        const QString pkgText = QString::fromUtf8(pkgbuild);
        const QString srcText =
            QString::fromUtf8(aurFetchFileBlocking(base, QStringLiteral(".SRCINFO"), nullptr, m_aurBase));
        const SrcInfo info = parseSrcInfo(srcText);
        QList<Finding> findings = scanPkgbuild(pkgText, info);

        // .SRCINFO is the uploader's own summary and nothing checks it against the PKGBUILD, so the install scripts
        // come from both, and a disagreement is itself a finding.
        QStringList installFiles;
        if (!info.installFile.isEmpty()) {
            installFiles << info.installFile;
        }
        for (const QString &f : pkgbuildInstallFiles(pkgText, info)) {
            if (f.contains(QLatin1Char('$'))) {
                findings.append({Finding::Warning,
                                 0,
                                 tr("The PKGBUILD names an install script Wrangler cannot work out (%1); check it in "
                                    "the helper's review before building")
                                     .arg(f),
                                 {}});
                continue;
            }
            if (!installFiles.contains(f)) {
                findings.append({Finding::Danger,
                                 0,
                                 tr("The PKGBUILD uses an install script (%1) that .SRCINFO does not list: the "
                                    "recipe's summary does not match the recipe")
                                     .arg(f),
                                 {}});
                installFiles << f;
            }
        }
        QMap<QString, QString> installTexts;
        for (const QString &f : std::as_const(installFiles)) {
            if (safeRepoFileName(f)) {
                const QString text = QString::fromUtf8(aurFetchFileBlocking(base, f, nullptr, m_aurBase));
                installTexts.insert(f, text);
                for (Finding fd : scanInstallScript(text)) {
                    fd.message = QStringLiteral("%1: %2").arg(f, fd.message);
                    findings.append(fd);
                }
            }
        }
        const QString installFile = installFiles.value(0);
        const QString installText = installTexts.value(installFile);

        // Files from the package's own repository that the build uses: patches, scripts, service files.
        constexpr int MaxLocalFiles = 30;
        QVariantList extraFiles;
        QMap<QString, QString> localTexts;
        const QStringList locals = localSourceFiles(info);
        for (qsizetype i = 0; i < locals.size(); ++i) {
            const QString &f = locals.at(i);
            if (i >= MaxLocalFiles) {
                findings.append({Finding::Note,
                                 0,
                                 tr("%n more file(s) from the package repository are not shown here", nullptr,
                                    int(locals.size() - MaxLocalFiles)),
                                 {}});
                break;
            }
            if (installTexts.contains(f)) {
                continue;
            }
            const QByteArray raw = aurFetchFileBlocking(base, f, nullptr, m_aurBase);
            const bool binary = raw.contains('\0') || raw.size() > MaxShownBytes;
            const QString text = binary ? QString() : QString::fromUtf8(raw);
            localTexts.insert(f, reviewText(raw));
            extraFiles.append(QVariantMap{
                {QStringLiteral("name"), f},
                {QStringLiteral("content"),
                 binary ? tr("(not shown: binary or larger than %1)").arg(QLocale().formattedDataSize(MaxShownBytes))
                        : text}});
            if (!binary) {
                for (Finding fd : scanPkgbuild(text)) {
                    fd.message = QStringLiteral("%1: %2").arg(f, fd.message);
                    findings.append(fd);
                }
            }
        }
        for (auto it = installTexts.cbegin(); it != installTexts.cend(); ++it) {
            if (it.key() != installFile) {
                extraFiles.append(
                    QVariantMap{{QStringLiteral("name"), it.key()}, {QStringLiteral("content"), it.value()}});
            }
        }
        findings.append({Finding::Note,
                         0,
                         tr("Reviewed here: PKGBUILD, %n install script(s) and %1 file(s) from the package repository. "
                            "The helper shows the whole repository again before it builds.",
                            nullptr, int(installTexts.size()))
                             .arg(localTexts.size()),
                         {}});
        std::stable_sort(findings.begin(), findings.end(),
                         [](const Finding &a, const Finding &b) { return a.severity > b.severity; });
        QVariantList fl;
        int danger = 0, warn = 0;
        for (const Finding &f : std::as_const(findings)) {
            danger += f.severity == Finding::Danger;
            warn += f.severity == Finding::Warning;
            fl.append(QVariantMap{{QStringLiteral("severity"), int(f.severity)},
                                  {QStringLiteral("line"), f.line},
                                  {QStringLiteral("message"), f.message},
                                  {QStringLiteral("excerpt"), f.excerpt}});
        }
        // What changed since the last recipe the user approved for this package, if there was one.
        b.aurBase = base;
        b.reviewFiles = {{QStringLiteral("PKGBUILD"), pkgText}, {QStringLiteral(".SRCINFO"), srcText}};
        for (auto it = installTexts.cbegin(); it != installTexts.cend(); ++it) {
            b.reviewFiles.insert(it.key(), it.value());
        }
        for (auto it = localTexts.cbegin(); it != localTexts.cend(); ++it) {
            b.reviewFiles.insert(it.key(), it.value());
        }
        const QMap<QString, QString> before = ReviewStore(m_reviewDir).load(e.ref.id);
        QString diff = diffText(before.value(QStringLiteral("PKGBUILD")), pkgText);
        for (auto it = b.reviewFiles.cbegin(); it != b.reviewFiles.cend(); ++it) {
            if (it.key() == QLatin1String("PKGBUILD") || it.key() == QLatin1String(".SRCINFO")) {
                continue;
            }
            const QString d2 = diffText(before.value(it.key()), it.value());
            diff += d2.isEmpty() ? QString() : QStringLiteral("\n--- %1 ---\n%2").arg(it.key(), d2);
        }
        m[QStringLiteral("review")] =
            QVariantMap{{QStringLiteral("pkgbuild"), pkgText},
                        {QStringLiteral("installScript"), installText},
                        {QStringLiteral("installFile"), installFile},
                        {QStringLiteral("extraFiles"), extraFiles},
                        {QStringLiteral("findings"), fl},
                        {QStringLiteral("diff"), diff},
                        {QStringLiteral("previouslyReviewed"), !before.isEmpty()},
                        {QStringLiteral("changedSinceReview"), !before.isEmpty() && !diff.isEmpty()},
                        {QStringLiteral("maintainer"), e.publisher},
                        {QStringLiteral("details"), e.details},
                        {QStringLiteral("pageUrl"), e.url},
                        {QStringLiteral("dangerCount"), danger},
                        {QStringLiteral("warningCount"), warn}};
        // Dependencies: what the helper will have to fetch, from the repositories or from the AUR too.
        const Alpm::Context ctx = nativeContext();
        QVariantList deps;
        QStringList missing;
        int repoNew = 0, aurNew = 0;
        QList<QPair<QString, QString>> all; // dependency, kind
        for (const QString &d : info.depends) {
            all.append({d, QStringLiteral("runtime")});
        }
        for (const QString &d : info.makeDepends) {
            all.append({d, QStringLiteral("build")});
        }
        QList<QVariantMap> pending;
        for (const auto &[dep, kind] : std::as_const(all)) {
            const QString spec = dep.section(QLatin1Char(':'), 0, 0).trimmed();
            const Alpm::DepState st = Alpm::dependencyState(ctx, spec);
            QVariantMap dm{{QStringLiteral("name"), dependencyName(dep)},
                           {QStringLiteral("kind"), kind},
                           {QStringLiteral("state"), st == Alpm::DepState::Installed ? QStringLiteral("installed")
                                                     : st == Alpm::DepState::InRepo  ? QStringLiteral("repo")
                                                                                     : QStringLiteral("missing")}};
            if (st == Alpm::DepState::Missing) {
                missing << dependencyName(dep);
            }
            repoNew += st == Alpm::DepState::InRepo;
            pending.append(dm);
        }
        if (!missing.isEmpty()) {
            QSet<QString> inAur;
            for (const AurPackage &p : aurInfoBlocking(missing, nullptr, m_aurBase)) {
                inAur.insert(p.name);
            }
            for (QVariantMap &dm : pending) {
                if (dm.value(QStringLiteral("state")) == QLatin1String("missing")) {
                    const bool aur = inAur.contains(dm.value(QStringLiteral("name")).toString());
                    dm[QStringLiteral("state")] = aur ? QStringLiteral("aur") : QStringLiteral("unknown");
                    aurNew += aur;
                }
            }
        }
        for (const QVariantMap &dm : std::as_const(pending)) {
            deps.append(dm);
        }
        items.append(item(e.ref.id, e.version, QStringLiteral("AUR package"), 0, 0, QStringLiteral("new")));
        nodes.append(node(e.ref.id, e.ref.id, e.version, QStringLiteral("target"), int(Source::Aur)));
        for (const QVariantMap &dm : std::as_const(pending)) {
            const QString state = dm.value(QStringLiteral("state")).toString();
            if (state == QLatin1String("installed")) {
                continue;
            }
            items.append(item(dm.value(QStringLiteral("name")).toString(), QString(),
                              state == QLatin1String("repo") ? QStringLiteral("repository package")
                                                             : QStringLiteral("AUR package"),
                              0, 0, QStringLiteral("new")));
            nodes.append(node(dm.value(QStringLiteral("name")).toString(), dm.value(QStringLiteral("name")).toString(),
                              state, QStringLiteral("new"),
                              int(state == QLatin1String("repo") ? Source::Native : Source::Aur)));
            edges.append(edge(e.ref.id, dm.value(QStringLiteral("name")).toString()));
        }
        m[QStringLiteral("dependencies")] = deps;
        m[QStringLiteral("newCount")] = int(items.size());
        m[QStringLiteral("upgradeCount")] = 0;
        m[QStringLiteral("downloadBytes")] = qint64(0);
        m[QStringLiteral("deltaBytes")] = qint64(0);
        m[QStringLiteral("sizeUnknown")] = true; // sources are downloaded and compiled during the build
        m[QStringLiteral("needsReview")] = true;
        m[QStringLiteral("sandbox")] =
            sandboxFor(QStringLiteral("none"), tr("Not sandboxed: the build and the program both run as you."));
        if (danger > 0) {
            warnings << tr("%n serious finding(s) in the recipe. Read the highlighted lines before going on.", nullptr,
                           danger);
        }
        if (e.publisher == tr("orphaned")) {
            warnings << tr("Nobody maintains this package (orphaned).");
        }
        if (e.details.contains(tr("flagged out of date"))) {
            warnings << tr("It is flagged out of date: the recipe may build an old version or fail.");
        }
        if (!before.isEmpty() && !diff.isEmpty()) {
            warnings << tr("The recipe changed since you last approved it. The changes are shown first.");
        }
        warnings << tr("AUR packages are built from a recipe anyone can submit and nobody has checked. The build "
                       "compiles and runs code on your machine.");
        const QString helper = m_hasHelperOverride ? m_aurHelperOverride : detectAurHelper();
        b.aurCommand = aurHelperCommand(helper, e.ref.id);
        m[QStringLiteral("helper")] = helper;
        m[QStringLiteral("needsHelper")] = b.aurCommand.isEmpty();
        if (b.aurCommand.isEmpty()) {
            warnings << tr("Neither paru nor yay is installed, so Wrangler has no AUR helper to build with.");
        }
        m[QStringLiteral("commands")] = QStringList{b.aurCommand.join(QLatin1Char(' '))};
        break;
    }
    case Source::AppImage: {
        m[QStringLiteral("ok")] = !e.url.isEmpty();
        m[QStringLiteral("error")] =
            e.url.isEmpty() ? tr("This catalogue entry has no GitHub project to download from.") : QString();
        items.append(item(e.name, e.version, QStringLiteral("AppImage"), 0, 0, QStringLiteral("new")));
        nodes.append(node(e.name, e.name, QString(), QStringLiteral("target"), int(Source::AppImage)));
        m[QStringLiteral("newCount")] = 1;
        m[QStringLiteral("upgradeCount")] = 0;
        m[QStringLiteral("downloadBytes")] = qint64(0);
        m[QStringLiteral("deltaBytes")] = qint64(0);
        m[QStringLiteral("sandbox")] =
            sandboxFor(QStringLiteral("none"), tr("Not sandboxed: it runs with the same access as you."));
        warnings << tr("Community catalogue entry: nobody has verified this app. Wrangler downloads the latest release "
                       "from %1, shows its checksum, and never runs it.")
                        .arg(e.url);
        m[QStringLiteral("commands")] =
            QStringList{QStringLiteral("download the latest x86_64 AppImage from github.com/%1 into %2")
                            .arg(e.url, m_appImagePaths.library)};
        b.ref = e.url;
        break;
    }
    case Source::Game:
        // Steam does the installing: it asks where to put the game and shows the size before anything is downloaded.
        m[QStringLiteral("ok")] = true;
        m[QStringLiteral("launcher")] = QStringLiteral("steam");
        m[QStringLiteral("sandbox")] =
            sandboxFor(QStringLiteral("none"),
                       tr("Steam installs and updates this game. It asks where to put it and shows the size first."));
        m[QStringLiteral("commands")] = QStringList{QStringLiteral("steam steam://install/%1").arg(e.ref.id)};
        break;
    case Source::Container:
        m[QStringLiteral("ok")] = false;
        m[QStringLiteral("error")] = tr("Containers are managed with the container engine.");
        break;
    case Source::Unmanaged:
        m[QStringLiteral("ok")] = false;
        m[QStringLiteral("error")] = tr("Software installed by hand has no catalogue to install from.");
        break;
    }
    m[QStringLiteral("items")] = items;
    m[QStringLiteral("warnings")] = warnings;
    m[QStringLiteral("graph")] = QVariantMap{{QStringLiteral("nodes"), nodes}, {QStringLiteral("edges"), edges}};
    return b;
}

void InstallController::planApp(const QString &appKey)
{
    const auto it = m_apps.constFind(appKey);
    if (it == m_apps.constEnd()) {
        return;
    }
    for (const CatalogEntry &e : it->members) {
        auto *w = new QFutureWatcher<PlanBundle>(this);
        const QString memberKey = e.key();
        connect(w, &QFutureWatcherBase::finished, this, [this, w, appKey, memberKey] {
            const PlanBundle b = w->result();
            w->deleteLater();
            m_plans.insert(memberKey, b);
            Q_EMIT planReady(appKey, memberKey, b.map);
        });
        w->setFuture(m_work.track(QtConcurrent::run([this, e] { return computePlan(e); })));
    }
}

QVariantMap InstallController::cachedPlan(const QString &memberKey) const
{
    return m_plans.value(memberKey).map;
}

void InstallController::showPlanGraph(const QString &memberKey)
{
    m_graph->setSpec(m_plans.value(memberKey).map.value(QStringLiteral("graph")).toMap());
}

// ---------------------------------------------------------------- install

std::optional<JobSpec> InstallController::installSpec(const CatalogEntry &e, bool acceptClassic, bool addToMenu)
{
    const auto it = m_plans.constFind(e.key());
    if (it == m_plans.constEnd() || !it->map.value(QStringLiteral("ok")).toBool()) {
        Q_EMIT notice(tr("Review the plan first; there is nothing valid to install yet."));
        return std::nullopt;
    }
    const PlanBundle b = *it;
    const Executors ex = m_exec;
    const QString title = tr("Install %1 (%2)").arg(e.name, sourceName(e.ref.source));
    switch (e.ref.source) {
    case Source::Aur:
        Q_EMIT notice(tr("AUR packages are installed from their review screen."));
        return std::nullopt;
    case Source::Native: {
        const QStringList targets{e.ref.id}, expected = b.expected;
        return JobSpec{title, Source::Native, [ex, targets, expected] { return ex.installPackages(targets, expected); },
                       b.map.value(QStringLiteral("commands")).toStringList()};
    }
    case Source::Flatpak: {
        const QString inst = b.installation, remote = b.remote, ref = b.ref;
        return JobSpec{title, Source::Flatpak, [ex, inst, remote, ref] { return ex.installFlatpak(inst, remote, ref); },
                       b.map.value(QStringLiteral("commands")).toStringList()};
    }
    case Source::Snap: {
        if (b.classic && !acceptClassic) {
            Q_EMIT notice(tr("This snap is not sandboxed. Confirm that you want to install it anyway."));
            return std::nullopt;
        }
        const QString name = e.ref.id, channel = b.channel;
        const bool classic = b.classic;
        return JobSpec{title, Source::Snap,
                       [ex, name, channel, classic] { return ex.installSnap(name, channel, classic); },
                       b.map.value(QStringLiteral("commands")).toStringList()};
    }
    case Source::AppImage: {
        const AppImagePaths paths = m_appImagePaths;
        const QString repo = e.url, name = e.name, api = m_githubApi;
        const bool dry = m_exec.mode() == Executors::DryRun;
        const QStringList cmds = b.map.value(QStringLiteral("commands")).toStringList();
        return JobSpec{title, Source::AppImage,
                       [paths, repo, name, addToMenu, api, dry, cmds]() -> Job * {
                           if (dry) {
                               return new DryRunJob(cmds);
                           }
                           auto *job = new HubInstallJob(paths, repo, name, addToMenu);
                           job->setApiBase(api);
                           return job;
                       },
                       cmds};
    }
    case Source::Game:
    case Source::Container:
    case Source::Unmanaged:
        break;
    }
    return std::nullopt;
}

int InstallController::queueInstall(const CatalogEntry &e, bool acceptClassic, bool addToMenu)
{
    const std::optional<JobSpec> spec = installSpec(e, acceptClassic, addToMenu);
    return spec ? m_queue->enqueue(spec->title, spec->source, spec->factory, spec->commands) : 0;
}

int InstallController::install(const QString &memberKey, bool acceptClassic, bool addToMenu)
{
    const auto it = m_members.constFind(memberKey);
    return it == m_members.constEnd() ? 0 : queueInstall(*it, acceptClassic, addToMenu);
}

int InstallController::installAur(const QString &memberKey, bool reviewedConfirmed)
{
    const auto mi = m_members.constFind(memberKey);
    const auto pi = m_plans.constFind(memberKey);
    if (mi == m_members.constEnd() || mi->ref.source != Source::Aur || pi == m_plans.constEnd() ||
        !pi->map.value(QStringLiteral("ok")).toBool()) {
        Q_EMIT notice(tr("Review the recipe first; there is nothing valid to build yet."));
        return 0;
    }
    if (!reviewedConfirmed) {
        Q_EMIT notice(tr("Confirm that you have read the recipe before building."));
        return 0;
    }
    const PlanBundle b = *pi;
    if (b.aurCommand.isEmpty()) {
        Q_EMIT notice(tr("No AUR helper (paru or yay) is installed."));
        return 0;
    }
    const CatalogEntry e = *mi;
    // Remember exactly what was shown and approved, so an update can show what changed.
    ReviewStore(m_reviewDir).save(e.ref.id, b.reviewFiles);
    const QString installedKey = installedKeyFor(e);
    const QString oldVersion = installedKey.isEmpty()
                                   ? QString()
                                   : m_inventory->details(installedKey).value(QStringLiteral("version")).toString();
    const QString title = oldVersion.isEmpty() ? tr("Install %1 (AUR, built in a terminal)").arg(e.name)
                                               : tr("Update %1 (AUR, built in a terminal)").arg(e.name);
    const QStringList cmd = b.aurCommand;
    const QStringList commandLines{cmd.join(QLatin1Char(' '))};
    if (m_exec.mode() == Executors::DryRun) {
        return m_queue->enqueue(
            title, Source::Aur, [commandLines] { return new DryRunJob(commandLines); }, commandLines);
    }
    TerminalLauncher *launcher = m_launcher;
    const Alpm::Context ctx = nativeContext();
    const QString name = e.ref.id;
    // An update: the package is already installed, so "installed" proves nothing. Success is the version changing.
    return m_queue->enqueue(
        title, Source::Aur,
        [launcher, title, cmd, ctx, name, oldVersion, base = b.aurBase, files = b.reviewFiles, aurBase = m_aurBase] {
            auto *job = new AurTerminalJob(
                launcher, title, cmd,
                [ctx, name, oldVersion] {
                    if (oldVersion.isEmpty()) {
                        return Alpm::isInstalled(ctx, name);
                    }
                    for (const Alpm::InstalledPackage &p : Alpm::foreignPackages(ctx)) {
                        if (p.name == name) {
                            return Alpm::versionCompare(oldVersion, p.version) < 0;
                        }
                    }
                    return false;
                },
                geteuid() == 0);
            // The helper clones the recipe again when it builds. Make sure that is still what the user read; the
            // remaining window is the few seconds until the helper clones, and the helper shows its own review.
            job->setPrecheck([base, files, aurBase] { return recipeChangedSince(base, files, aurBase); });
            return job;
        },
        commandLines);
}

int InstallController::refreshNativeDatabases()
{
    const Executors ex = m_exec;
    return m_queue->enqueue(tr("Refresh package databases"), Source::Native, [ex] { return ex.refreshDatabases(); },
                            {QStringLiteral("pacman -Sy")});
}

QVariantMap InstallController::previewSwitch(const QString &installedKey) const
{
    return m_removal->switchPreview(installedKey);
}

int InstallController::switchSource(const QString &toMemberKey, const QString &installedKey, bool acceptClassic)
{
    const auto member = m_members.constFind(toMemberKey);
    if (member == m_members.constEnd()) {
        return 0;
    }
    const std::optional<JobSpec> install = installSpec(*member, acceptClassic, true);
    if (!install) {
        return 0;
    }
    // One task with two steps, so the page that follows it shows both and says plainly how it ended. The old
    // version goes only after the new one is installed, so a failed install never leaves you with neither.
    const QString oldName = m_inventory->details(installedKey).value(QStringLiteral("name")).toString();
    const QString shown = oldName.isEmpty() ? member->name : oldName;
    RemovalController *removal = m_removal;
    QList<SequenceJob::Step> steps;
    steps.append({install->title, install->factory});
    steps.append({tr("Remove the old %1").arg(shown), [removal, installedKey, shown]() -> Job * {
                      // Planned now, from what is installed now: the install has changed the system since the click.
                      QString problem;
                      const QList<JobSpec> specs = removal->removalSpecs({installedKey}, true, false, &problem);
                      if (specs.isEmpty()) {
                          return new FunctionJob([problem, shown](Job &job) {
                              job.log(
                                  QObject::tr("The new version is installed, but the old %1 could not be removed: %2")
                                      .arg(shown, problem));
                              job.log(QObject::tr("It is still installed; remove it from the Installed page."));
                              return JobOutcome{false, problem};
                          });
                      }
                      if (specs.size() == 1) {
                          return specs.first().factory();
                      }
                      QList<SequenceJob::Step> parts;
                      for (const JobSpec &s : specs) {
                          parts.append({s.title, s.factory});
                      }
                      return new SequenceJob(parts);
                  }});
    QStringList commands = install->commands;
    QString ignored;
    for (const JobSpec &s : removal->removalSpecs({installedKey}, true, false, &ignored)) {
        commands << s.commands;
    }
    const int id = m_queue->enqueue(
        tr("Switch %1 to %2").arg(shown, sourceName(member->ref.source)), install->source,
        [steps] { return new SequenceJob(steps); }, commands);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_queue, &JobQueue::jobFinished, this,
                    [this, conn, id](int done, bool ok, const QString &, const QString &summary) {
                        if (done != id) {
                            return;
                        }
                        disconnect(*conn);
                        if (!ok) {
                            Q_EMIT notice(tr("Switching did not finish: %1").arg(summary));
                        }
                    });
    return id;
}

// ---------------------------------------------------------------- switching many at once

void InstallController::planSwitches(const QList<SwitchRequest> &requests,
                                     std::function<void(const QVariantMap &)> done)
{
    const int generation = ++m_bulkGeneration;
    struct Result {
        Alpm::Plan native;
        QStringList nativeNames;                         // what is planned in the end
        bool filesChecked = false;                       // pacman's file lists were there
        QHash<QString, QList<Alpm::FileInTheWay>> files; // target -> files in the way of it (or of what it pulls in)
        QStringList blocked;      // targets left out: files in the way the user has not agreed to move
        QList<PlanBundle> others; // in the order of the non-native requests
    };
    // Each old copy must be removable before anything is installed for it, or the switch would leave two copies.
    QHash<QString, QString> cannotRemove;
    for (const SwitchRequest &r : requests) {
        QString problem;
        if (m_removal->removalSpecs({r.installedKey}, true, false, &problem).isEmpty()) {
            cannotRemove.insert(r.installedKey, problem);
        }
    }
    QStringList nativeNames;
    QSet<QString> mayMove;
    QList<CatalogEntry> others;
    for (const SwitchRequest &r : requests) {
        if (r.leftover || cannotRemove.contains(r.installedKey)) {
            continue; // nothing to install
        }
        if (r.to.ref.source == Source::Native) {
            nativeNames << r.to.ref.id;
            if (r.setAside) {
                mayMove.insert(r.to.ref.id);
            }
        } else {
            others << r.to;
        }
    }
    const Alpm::Context ctx = nativeContext();
    auto *w = new QFutureWatcher<Result>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, requests, generation, done, cannotRemove] {
        const Result res = w->result();
        w->deleteLater();
        if (generation != m_bulkGeneration) {
            return; // a newer review was asked for
        }
        m_bulk = {};
        QVariantList rows;
        qint64 download = 0;
        int okCount = 0, classicCount = 0;
        QStringList commands;
        const bool nativeOk = res.nativeNames.isEmpty() || res.native.ok;
        if (!res.nativeNames.isEmpty()) {
            m_bulk.nativeExpected = res.native.names();
            m_bulk.nativeNames = res.nativeNames;
            m_bulk.nativeOk = res.native.ok;
            download += res.native.downloadBytes;
            commands << QStringLiteral("pacman -Syu --needed -- %1").arg(res.nativeNames.join(QLatin1Char(' ')));
        }
        auto filesList = [](const QList<Alpm::FileInTheWay> &files) {
            QVariantList out;
            for (const Alpm::FileInTheWay &f : files) {
                out.append(QVariantMap{{QStringLiteral("path"), f.path},
                                       {QStringLiteral("package"), f.package},
                                       {QStringLiteral("size"), f.size},
                                       {QStringLiteral("modified"), f.modified}});
            }
            return out;
        };
        int other = 0;
        for (const SwitchRequest &r : requests) {
            QVariantMap row{{QStringLiteral("key"), r.installedKey},
                            {QStringLiteral("name"), r.name},
                            {QStringLiteral("fromName"), sourceName(r.from)},
                            {QStringLiteral("toName"), sourceName(r.to.ref.source)},
                            {QStringLiteral("version"), r.to.version},
                            {QStringLiteral("fromVersion"), r.fromVersion},
                            {QStringLiteral("leftover"), r.leftover}};
            bool ok = false;
            if (cannotRemove.contains(r.installedKey)) {
                row[QStringLiteral("error")] =
                    tr("The old copy cannot be removed from here: %1").arg(cannotRemove.value(r.installedKey));
            } else if (r.leftover) {
                ok = true; // both are installed already: only the old copy goes
            } else if (r.to.ref.source == Source::Native) {
                const QString t = r.to.ref.id;
                const QList<Alpm::FileInTheWay> files = res.files.value(t);
                row[QStringLiteral("files")] = filesList(files);
                row[QStringLiteral("batched")] = true;
                if (res.blocked.contains(t)) {
                    row[QStringLiteral("error")] = tr("%n file(s) that no package owns are in the way of the new copy.",
                                                      nullptr, int(files.size()));
                    row[QStringLiteral("canSetAside")] = true;
                } else {
                    ok = res.native.ok;
                    row[QStringLiteral("error")] = res.native.error;
                    row[QStringLiteral("setAside")] = !files.isEmpty();
                    row[QStringLiteral("canSetAside")] = !files.isEmpty();
                    if (ok) {
                        for (const Alpm::FileInTheWay &f : files) {
                            if (!m_bulk.setAside.contains(f.path)) {
                                m_bulk.setAside << f.path;
                            }
                        }
                    }
                }
            } else {
                const PlanBundle &b = res.others.at(other++);
                m_plans.insert(r.to.key(), b);
                ok = b.map.value(QStringLiteral("ok")).toBool();
                row[QStringLiteral("error")] = b.map.value(QStringLiteral("error"));
                row[QStringLiteral("warnings")] = b.map.value(QStringLiteral("warnings"));
                row[QStringLiteral("downloadBytes")] = b.map.value(QStringLiteral("downloadBytes"));
                row[QStringLiteral("classic")] = b.classic;
                if (ok) {
                    download += b.map.value(QStringLiteral("downloadBytes")).toLongLong();
                    commands << b.map.value(QStringLiteral("commands")).toStringList();
                    classicCount += b.classic;
                }
            }
            if (ok) {
                QString ignored;
                for (const JobSpec &s : m_removal->removalSpecs({r.installedKey}, true, false, &ignored)) {
                    commands << s.commands;
                }
                m_bulk.requests << r;
                ++okCount;
            }
            row[QStringLiteral("ok")] = ok;
            rows << row;
        }
        QStringList warnings = res.native.warnings;
        if (res.native.systemUpgrade && !res.nativeNames.isEmpty()) {
            warnings.prepend(tr("Your system is behind the package lists, so Arch requires updating it together with "
                                "these installs (%1 packages are upgraded).")
                                 .arg(res.native.upgrade.size()));
        }
        const bool anyNative = !res.nativeNames.isEmpty() || !res.blocked.isEmpty();
        const QVariantMap plan{{QStringLiteral("ok"), okCount > 0},
                               {QStringLiteral("rows"), rows},
                               {QStringLiteral("okCount"), okCount},
                               {QStringLiteral("failedCount"), int(requests.size()) - okCount},
                               {QStringLiteral("nativeCount"), int(res.nativeNames.size())},
                               {QStringLiteral("nativeOk"), nativeOk},
                               {QStringLiteral("nativeError"), res.native.error},
                               {QStringLiteral("nativeNew"), int(res.native.install.size())},
                               {QStringLiteral("nativeUpgrades"), int(res.native.upgrade.size())},
                               {QStringLiteral("downloadBytes"), download},
                               {QStringLiteral("classicCount"), classicCount},
                               {QStringLiteral("filesChecked"), !anyNative || res.filesChecked},
                               {QStringLiteral("setAsideCount"), int(m_bulk.setAside.size())},
                               {QStringLiteral("warnings"), warnings},
                               {QStringLiteral("needsHelper"), !res.nativeNames.isEmpty() && !helperInstalled()},
                               {QStringLiteral("commands"), commands}};
        m_bulk.planned = true;
        done(plan);
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, ctx, nativeNames, mayMove, others] {
        Result r;
        QStringList names = nativeNames;
        // One transaction for all of them: planned and installed together, like the system upgrade it includes. An
        // app with files in the way that the user has not agreed to move is left out, and the rest planned again.
        for (int round = 0; round < 4 && !names.isEmpty(); ++round) {
            r.native = Alpm::planInstall(ctx, names, Alpm::SystemUpgrade::Yes);
            if (!r.native.ok) {
                break;
            }
            const Alpm::FilesCheck check = Alpm::filesInTheWay(ctx, r.native.names());
            r.filesChecked = check.checked;
            // Which app each file is in the way of: its own package, or one it pulls in. A file of a package only
            // the system upgrade brings is in the way of all of them.
            QHash<QString, QStringList> needs;
            for (const Alpm::PackageChange &c : r.native.install + r.native.upgrade) {
                needs.insert(c.name, c.needs);
            }
            QHash<QString, QList<Alpm::FileInTheWay>> files;
            for (const Alpm::FileInTheWay &f : check.files) {
                QStringList whose;
                for (const QString &t : std::as_const(names)) {
                    QSet<QString> seen;
                    QStringList todo{t};
                    while (!todo.isEmpty()) {
                        const QString p = todo.takeLast();
                        if (!seen.contains(p)) {
                            seen.insert(p);
                            todo << needs.value(p);
                        }
                    }
                    if (seen.contains(f.package)) {
                        whose << t;
                    }
                }
                for (const QString &t : whose.isEmpty() ? names : whose) {
                    files[t].append(f);
                }
            }
            QStringList blocked;
            for (const QString &t : std::as_const(names)) {
                if (!files.value(t).isEmpty() && !mayMove.contains(t)) {
                    blocked << t;
                    r.files.insert(t, files.value(t));
                }
            }
            for (const QString &t : std::as_const(names)) {
                if (!blocked.contains(t)) {
                    r.files.insert(t, files.value(t));
                }
            }
            if (blocked.isEmpty()) {
                break;
            }
            r.blocked << blocked;
            for (const QString &t : std::as_const(blocked)) {
                names.removeAll(t);
            }
            r.native = {};
        }
        r.nativeNames = names;
        if (names.isEmpty()) {
            r.native = {};
        }
        for (const CatalogEntry &e : others) {
            r.others << computePlan(e);
        }
        return r;
    })));
}

void InstallController::planEntry(const CatalogEntry &entry, std::function<void(const QVariantMap &)> done)
{
    auto *w = new QFutureWatcher<PlanBundle>(this);
    const QString key = entry.key();
    connect(w, &QFutureWatcherBase::finished, this, [this, w, key, done] {
        const PlanBundle b = w->result();
        w->deleteLater();
        m_plans.insert(key, b);
        done(b.map);
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, entry] { return computePlan(entry); })));
}

int InstallController::queueSwitches(bool acceptClassic)
{
    if (!m_bulk.planned || m_bulk.requests.isEmpty()) {
        Q_EMIT notice(tr("Review the switches first; there is nothing valid to do yet."));
        return 0;
    }
    const BulkPlan bulk = m_bulk;
    m_bulk = {}; // a plan is used once: the system changes as soon as it runs
    RemovalController *removal = m_removal;
    const Executors ex = m_exec;
    QList<SequenceJob::Step> steps;
    QStringList commands;
    // Each old copy goes only once its replacement is in, so a failed install never leaves an app with neither.
    auto removeStep = [removal](const QString &installedKey, const QString &shown,
                                std::function<bool()> installed) -> SequenceJob::Step {
        return {tr("Remove the old %1").arg(shown),
                [removal, installedKey, shown, installed]() -> Job * {
                    if (!installed()) {
                        return new FunctionJob([shown](Job &) {
                            return JobOutcome{
                                true, QObject::tr("Kept the old %1: the new one was not installed.").arg(shown)};
                        });
                    }
                    QString problem;
                    const QList<JobSpec> specs = removal->removalSpecs({installedKey}, true, false, &problem);
                    if (specs.isEmpty()) {
                        return new FunctionJob([problem, shown](Job &job) {
                            job.log(QObject::tr("The new version is installed, but the old %1 could not be removed: %2")
                                        .arg(shown, problem));
                            return JobOutcome{false, problem};
                        });
                    }
                    if (specs.size() == 1) {
                        return specs.first().factory();
                    }
                    QList<SequenceJob::Step> parts;
                    for (const JobSpec &s : specs) {
                        parts.append({s.title, s.factory});
                    }
                    return new SequenceJob(parts);
                },
                false};
    };
    // Marks `flag` once the install a step makes has finished well.
    auto tracked = [](std::function<Job *()> make, std::shared_ptr<bool> flag) {
        return [make, flag]() -> Job * {
            Job *job = make();
            QObject::connect(job, &Job::finished, job, [flag](bool ok) { *flag = ok; });
            return job;
        };
    };
    QList<SwitchRequest> nativeOnes;
    auto nativeIn = std::make_shared<QSet<QString>>(); // the package-repository targets that went in
    if (bulk.nativeOk && !bulk.nativeNames.isEmpty()) {
        const QStringList targets = bulk.nativeNames, expected = bulk.nativeExpected;
        Alpm::InstallOptions options;
        options.setAside = bulk.setAside;
        options.oneByOne = true; // one that cannot go in does not hold back the others
        steps.append({tr("Install %n app(s) from the package repositories", nullptr, int(targets.size())),
                      [ex, targets, expected, options, nativeIn]() -> Job * {
                          Job *job = ex.installPackages(targets, expected, options);
                          QObject::connect(job, &Job::finished, job, [job, targets, nativeIn](bool ok) {
                              const QStringList in =
                                  ok ? targets : job->resultData().value(QStringLiteral("installed")).toStringList();
                              *nativeIn = QSet<QString>(in.begin(), in.end());
                          });
                          return job;
                      },
                      false});
        commands << QStringLiteral("pacman -Syu --needed -- %1").arg(targets.join(QLatin1Char(' ')));
        for (const SwitchRequest &r : bulk.requests) {
            if (r.to.ref.source == Source::Native && !r.leftover) {
                nativeOnes << r;
            }
        }
    }
    QStringList oldKeys;
    for (const SwitchRequest &r : std::as_const(nativeOnes)) {
        const QString target = r.to.ref.id;
        steps.append(removeStep(r.installedKey, r.name, [nativeIn, target] { return nativeIn->contains(target); }));
        oldKeys << r.installedKey;
    }
    int switched = int(nativeOnes.size());
    for (const SwitchRequest &r : bulk.requests) {
        if (r.leftover) {
            // The preferred copy is installed already: only the old one goes.
            steps.append(removeStep(r.installedKey, r.name, [] { return true; }));
            oldKeys << r.installedKey;
            ++switched;
            continue;
        }
        if (r.to.ref.source == Source::Native) {
            continue;
        }
        if (m_plans.value(r.to.key()).classic && !acceptClassic) {
            continue; // the user did not allow an unsandboxed snap: that app stays as it is
        }
        const std::optional<JobSpec> install = installSpec(r.to, acceptClassic, true);
        if (!install) {
            continue; // a classic snap not accepted, or a plan that went away: that app is left as it is
        }
        auto flag = std::make_shared<bool>(false);
        steps.append({install->title, tracked(install->factory, flag), false});
        commands << install->commands;
        steps.append(removeStep(r.installedKey, r.name, [flag] { return *flag; }));
        oldKeys << r.installedKey;
        ++switched;
    }
    if (switched == 0) {
        return 0;
    }
    for (const QString &key : std::as_const(oldKeys)) {
        QString ignored;
        for (const JobSpec &s : removal->removalSpecs({key}, true, false, &ignored)) {
            commands << s.commands;
        }
    }
    // One task, run in order: two package managers never work on the system at the same time, and the page that
    // follows it shows every step and how each ended. It waits in pacman's line because it uses pacman.
    const int id = m_queue->enqueue(
        tr("Switch %n app(s) to your preferred source", nullptr, switched), Source::Native,
        [steps] { return new SequenceJob(steps); }, commands);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_queue, &JobQueue::jobFinished, this,
                    [this, conn, id](int done, bool ok, const QString &, const QString &summary) {
                        if (done != id) {
                            return;
                        }
                        disconnect(*conn);
                        if (!ok) {
                            Q_EMIT notice(tr("Not every switch finished: %1").arg(summary));
                        }
                    });
    return id;
}

// ---------------------------------------------------------------- matching

void InstallController::splitMember(const QString &memberKey)
{
    m_prefs->splitEntry(memberKey);
    search(m_query);
}

void InstallController::mergeApps(const QString &a, const QString &b)
{
    const auto ia = m_apps.constFind(a), ib = m_apps.constFind(b);
    if (ia == m_apps.constEnd() || ib == m_apps.constEnd() || ia->members.isEmpty() || ib->members.isEmpty()) {
        return;
    }
    m_prefs->mergeEntries(ia->members.first().key(), ib->members.first().key());
    search(m_query);
}

QString InstallController::notSameReportUrl(const QString &memberKey, const QString &appKey) const
{
    const auto app = m_apps.constFind(appKey);
    if (app == m_apps.constEnd()) {
        return {};
    }
    QList<CatalogEntry> reported, rest;
    for (const CatalogEntry &e : app->members) {
        (e.key() == memberKey ? reported : rest).append(e);
    }
    if (reported.isEmpty() || rest.isEmpty()) {
        return {};
    }
    return matchReportUrl(MatchReportKind::NotSame, reported, rest, QCoreApplication::applicationVersion())
        .toString(QUrl::FullyEncoded);
}

QString InstallController::sameAppReportUrl(const QString &a, const QString &b) const
{
    const auto ia = m_apps.constFind(a), ib = m_apps.constFind(b);
    if (ia == m_apps.constEnd() || ib == m_apps.constEnd() || ia->members.isEmpty() || ib->members.isEmpty()) {
        return {};
    }
    return matchReportUrl(MatchReportKind::Same, ia->members, ib->members, QCoreApplication::applicationVersion())
        .toString(QUrl::FullyEncoded);
}
} // namespace Wrangler

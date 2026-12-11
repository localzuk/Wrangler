// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <optional>

#include "appimage/AppImagePaths.h"
#include "aur/AurInstall.h"
#include "aur/PkgbuildReview.h"
#include "catalog/BrowseFilter.h"
#include "catalog/CatalogService.h"
#include "games/GameScanner.h"
#include "helper/AlpmOps.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "jobs/PendingWork.h"
#include "model/ItemListModel.h"
#include "model/PlanGraphModel.h"
#include "model/Preferences.h"
#include "model/RemovalController.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace Wrangler
{
class SteamDescriptions;
// Browse, search, preview and install. Every install shows a plan first; the plan is computed by the package
// manager's own resolver and is the same list the install is then checked against.
class InstallController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(QString query READ query NOTIFY resultsChanged)
    Q_PROPERTY(QString category READ category NOTIFY resultsChanged) // key of the category being explored, or ""
    // Exploring a category is paged: how many apps match in all, which page this is (from 0), and how many a page
    // holds.
    Q_PROPERTY(int categoryTotal READ categoryTotal NOTIFY resultsChanged)
    Q_PROPERTY(int page READ page NOTIFY resultsChanged)
    Q_PROPERTY(int pageSize READ pageSize NOTIFY resultsChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY resultsChanged)
    // Narrowing and ordering what is listed (see setFilter). Sorting by rating, and a minimum rating, only mean
    // something while ratings are shown.
    Q_PROPERTY(int filterSources READ filterSources NOTIFY filterChanged)
    Q_PROPERTY(QString filterLicense READ filterLicense NOTIFY filterChanged)
    Q_PROPERTY(double filterMinRating READ filterMinRating NOTIFY filterChanged)
    Q_PROPERTY(int filterSort READ filterSort NOTIFY filterChanged)
    Q_PROPERTY(bool filterActive READ filterActive NOTIFY filterChanged)
    Q_PROPERTY(bool ratingsEnabled READ ratingsEnabled NOTIFY ratingsChanged)
    Q_PROPERTY(bool indexReady READ indexReady NOTIFY indexChanged)
    Q_PROPERTY(bool indexBuilding READ indexBuilding NOTIFY indexChanged)
    // False until the index has first been looked at (off the UI thread): pages show "Reading the catalogue…".
    Q_PROPERTY(bool indexKnown READ indexKnown NOTIFY indexChanged)
    Q_PROPERTY(QString indexInfo READ indexInfo NOTIFY indexChanged)
    Q_PROPERTY(QObject *preferences READ preferences CONSTANT)
    Q_PROPERTY(QObject *planGraph READ planGraph CONSTANT)
    // The Overview's suggestions: [{key, title, apps: [app maps]}], empty when switched off or not ready.
    Q_PROPERTY(QVariantList showcase READ showcase NOTIFY showcaseChanged)
    Q_PROPERTY(bool dryRun READ dryRun CONSTANT)
    Q_PROPERTY(bool helperInstalled READ helperInstalled CONSTANT)
  public:
    InstallController(CatalogService *catalog, ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                      RemovalController *removal, Preferences *prefs, const AppImagePaths &appImagePaths,
                      QObject *parent = nullptr);

    // Tests point native planning at a scratch repository instead of the live pacman configuration.
    void setNativeContext(const Alpm::Context &ctx);
    void setSnapSocket(const QString &path) { m_snapSocket = path; }
    void setGithubApi(const QString &base) { m_githubApi = base; }
    // AUR builds run in the user's terminal; the app supplies the launcher. Without one, AUR installs are refused.
    void setTerminalLauncher(TerminalLauncher *launcher) { m_launcher = launcher; }
    void setAurBase(const QString &base) { m_aurBase = base; }
    void setReviewDir(const QString &dir) { m_reviewDir = dir; }
    void setAurHelper(const QString &helper)
    {
        m_aurHelperOverride = helper;
        m_hasHelperOverride = true;
    } // tests
    QString hubCachePath() const { return m_hubCache; }
    QVariantList showcase() const { return m_showcase; }
    // Where the editors' list comes from (tests point this at a local server).
    void setPicksUrl(const QString &url) { m_picksUrl = url; }

    QVariantList results() const { return m_results; }
    bool searching() const { return m_searching; }
    QString query() const { return m_query; }
    QString category() const { return m_category; }
    int categoryTotal() const { return m_categoryTotal; }
    int page() const { return m_page; }
    int pageSize() const { return m_prefs->browsePageSize(); }
    int pageCount() const { return m_categoryTotal <= 0 ? 0 : (m_categoryTotal + pageSize() - 1) / pageSize(); }
    int filterSources() const { return int(m_filter.sources); }
    QString filterLicense() const { return m_filter.license; }
    double filterMinRating() const { return m_filter.minRating; }
    int filterSort() const { return int(m_filter.sort); }
    bool filterActive() const { return m_filter.active(); }
    bool ratingsEnabled() const { return m_prefs->showRatings(); }
    void setOdrsBase(const QString &base) { m_odrsBase = base; }
    void setRatingsCache(const QString &file) { m_ratingsCache = file; }
    // Where the game launchers are, so the library Steam knows about can be listed under Games. Not set: none listed.
    void setGamePaths(const GamePaths &paths) { m_gamePaths = paths; }
    bool indexReady() const;
    bool indexKnown() const;
    bool indexBuilding() const { return m_building; }
    QString indexInfo() const;
    QObject *preferences() const { return m_prefs; }
    QObject *planGraph() const { return m_graph; }
    bool dryRun() const { return m_exec.mode() == Executors::DryRun; }
    bool helperInstalled() const;

    Q_INVOKABLE void search(const QString &text);
    // Which sources (a bit mask, 0 = all), which licence family ("" = any, see licenseFamilies), the lowest average
    // rating (0 = any) and the order (BrowseFilter::Sort). Lists the current search or category again.
    Q_INVOKABLE void setFilter(int sources, const QString &license, double minRating, int sort);
    Q_INVOKABLE void clearFilter() { setFilter(0, QString(), 0, 0); }
    Q_INVOKABLE QVariantList licenseFamilies() const; // [{key, name}]
    // Ratings are downloaded at most weekly (or when `force`), kept next to the index and written into it.
    Q_INVOKABLE void refreshRatings(bool force = false);
    // An app's reviews from ODRS, by its AppStream id. Arrives via reviewsReady: {average, total, bars, reviews}, or
    // {disabled}, {none}, {error}.
    Q_INVOKABLE void loadReviews(const QString &appKey);
    // A game is on screen without a description: ask the Steam store for it, if the user allows. descriptionReady.
    Q_INVOKABLE void wantDescription(const QString &appid);
    SteamDescriptions *steamDescriptions() const { return m_descriptions; } // tests point it at a local server
    // Exploring: [{key, name, icon, count}] for the landing page, and one category's apps (A to Z), optionally
    // narrowed by `filter`. Results arrive in `results`, like a search.
    Q_INVOKABLE QVariantList categories() const;
    Q_INVOKABLE void browseCategory(const QString &key, const QString &filter = {});
    Q_INVOKABLE void goToPage(int page);    // of the category being explored; out of range is clamped
    Q_INVOKABLE void setPageSize(int size); // 50, 100 or 250; stays near the same apps
    // Rebuild when the index is missing, or stale under the user's refresh policy.
    Q_INVOKABLE void ensureIndex();
    // Works out the suggestions again, fetching the editors' list first if it is more than a week old.
    Q_INVOKABLE void refreshShowcase();
    Q_INVOKABLE void rebuildIndex();
    Q_INVOKABLE void
    updateCommunityCatalogue(); // fetches the AppImageHub feed; only when the user asked and enabled it

    // Work out what installing each source's version would do. Results arrive one by one via planReady.
    Q_INVOKABLE void planApp(const QString &appKey);
    Q_INVOKABLE void showPlanGraph(const QString &memberKey);
    Q_INVOKABLE QVariantMap cachedPlan(const QString &memberKey) const;

    // Queues the install of one source's version. `acceptClassic` must be true for classic snaps.
    // Returns the job id, or 0 if refused (no plan, not allowed, nothing to do).
    Q_INVOKABLE int install(const QString &memberKey, bool acceptClassic, bool addToMenu);
    // "Switch source": install from another source, then remove the old one once that worked.
    // AUR packages are built from a recipe anyone can submit, so installing one is a separate step: review the recipe,
    // confirm you read it, and the build starts in a terminal with your AUR helper.
    // The AUR helper Wrangler would use (paru, then yay), or "" when neither is installed.
    Q_INVOKABLE QString aurHelper() const { return m_hasHelperOverride ? m_aurHelperOverride : detectAurHelper(); }
    Q_INVOKABLE int installAur(const QString &memberKey, bool reviewedConfirmed);
    Q_INVOKABLE QVariantMap previewSwitch(const QString &installedKey) const;
    Q_INVOKABLE int switchSource(const QString &toMemberKey, const QString &installedKey, bool acceptClassic);
    Q_INVOKABLE int refreshNativeDatabases();

    // Switching many installed apps at once to the copy from a source the user prefers (Cleanup → Preferred sources).
    struct SwitchRequest {
        CatalogEntry to;
        QString installedKey; // refKey of the copy to remove once `to` is installed
        QString name;
        Source from = Source::Native;
        QString fromVersion;   // of the copy being replaced, to show next to the new one
        bool setAside = false; // the user agreed to move files no package owns out of the new copy's way
        bool leftover = false; // `to` is installed already: only the old copy is removed
    };
    // Plans them all off the UI thread; `done` gets the plan to show: {ok, rows:[{key, name, fromName, toName, ok,
    // error, warnings, downloadBytes, classic, leftover, files:[{path, package, size, modified}], canSetAside,
    // setAside}], okCount, failedCount, nativeCount, nativeNew, nativeUpgrades, downloadBytes, classicCount,
    // filesChecked, setAsideCount, warnings, needsHelper, commands}. An app whose new copy has files in the way that
    // no package owns is left out unless its request says setAside. The native ones are one pacman transaction, so
    // no install's plan goes stale because an earlier one upgraded the system.
    void planSwitches(const QList<SwitchRequest> &requests, std::function<void(const QVariantMap &)> done);
    // Plans installing one entry off the UI thread (Cleanup's comparison page); `done` gets the same map planReady
    // carries. The plan is kept, as planApp's are.
    void planEntry(const CatalogEntry &entry, std::function<void(const QVariantMap &)> done);
    // Queues what the last planSwitches planned as one task, and returns its id (0: nothing valid to do).
    // `acceptClassic` must be true for the classic snaps it listed to be included.
    int queueSwitches(bool acceptClassic);

    // Fix a wrong match. `entryKey`s come from the member lists in `results`.
    Q_INVOKABLE void splitMember(const QString &memberKey);
    Q_INVOKABLE void mergeApps(const QString &appKeyA, const QString &appKeyB);
    // A GitHub issue link reporting the wrong match, filled in with the entries involved (catalog/MatchReport.h).
    // Ask before splitting or merging: those search again, and the cards they name are gone.
    Q_INVOKABLE QString notSameReportUrl(const QString &memberKey, const QString &appKey) const;
    Q_INVOKABLE QString sameAppReportUrl(const QString &appKeyA, const QString &appKeyB) const;

  Q_SIGNALS:
    void resultsChanged();
    void searchingChanged();
    void indexChanged();
    void filterChanged();
    void ratingsChanged();
    void showcaseChanged();
    void reviewsReady(const QString &appKey, const QVariantMap &data);
    void descriptionReady(const QString &appid, const QString &text);
    void planReady(const QString &appKey, const QString &memberKey, const QVariantMap &plan);
    void notice(const QString &message);

  private:
    struct PlanBundle {
        QVariantMap map;
        QStringList expected; // native: package names the preview listed
        QString installation, remote, ref;
        QString channel;
        bool classic = false;
        QMap<QString, QString> reviewFiles; // AUR: the recipe files shown, remembered once the user confirms
        QString aurBase;                    // AUR: the package base the files came from
        QStringList aurCommand;
    };
    void applySearch(const QString &text, const QList<CatalogApp> &apps);
    void applyShowcase(const CatalogService::Showcase &showcase);
    void registerApp(const CatalogApp &app); // so its install window can be opened
    void fetchPicks();
    void requestPage(const QString &key, const QString &filter, int page);
    void applyCategory(const QString &key, const QString &filter, const QList<CatalogApp> &apps);
    QVariantMap appMap(const CatalogApp &app) const;
    QString installedKeyFor(const CatalogEntry &e) const;
    PlanBundle computePlan(const CatalogEntry &e) const;
    int queueInstall(const CatalogEntry &e, bool acceptClassic, bool addToMenu);
    // What installing `e` would run, or nothing (with a notice) when it cannot be installed from here.
    std::optional<JobSpec> installSpec(const CatalogEntry &e, bool acceptClassic, bool addToMenu);
    QString appKeyOf(const QString &memberKey) const;
    Alpm::Context nativeContext() const;
    QString configFile() const { return m_configFile; }

    CatalogService *m_catalog;
    ItemListModel *m_inventory;
    JobQueue *m_queue;
    Executors m_exec;
    RemovalController *m_removal;
    Preferences *m_prefs;
    PlanGraphModel *m_graph;
    AppImagePaths m_appImagePaths;
    QString m_snapSocket = QStringLiteral("/run/snapd.socket");
    QString m_githubApi = QStringLiteral("https://api.github.com");
    QString m_hubCache, m_configFile;
    std::optional<GamePaths> m_gamePaths;
    TerminalLauncher *m_launcher = nullptr;
    QString m_aurBase = QStringLiteral("https://aur.archlinux.org");
    QString m_reviewDir, m_aurHelperOverride;
    bool m_hasHelperOverride = false;
    bool m_hasNativeOverride = false;
    Alpm::Context m_nativeOverride;

    QVariantList m_results;
    QString m_query;
    QString m_category;
    QString m_catKey, m_catFilter; // the category view being paged
    int m_page = 0;
    int m_categoryTotal = 0;
    bool m_searching = false, m_building = false;
    QHash<QString, CatalogEntry> m_members;
    QHash<QString, CatalogApp> m_apps;
    QHash<QString, PlanBundle> m_plans;
    struct BulkPlan {
        bool planned = false;
        QList<SwitchRequest> requests; // only the ones whose plan worked
        QStringList nativeNames, nativeExpected;
        QStringList setAside; // files the user agreed may be moved out of the way
        bool nativeOk = false;
    };
    BulkPlan m_bulk;
    int m_bulkGeneration = 0;
    QHash<QString, QString> m_memberApp;
    BrowseFilter m_filter;
    QNetworkAccessManager *m_net = nullptr;
    QString m_odrsBase = QString::fromLatin1(OdrsBase), m_ratingsCache;
    bool m_fetchingRatings = false, m_ratingsWereOn = true;
    bool m_steamWasOn = true;
    bool m_suggestionsWereOn = true;
    bool m_fetchingPicks = false;
    bool m_showcasePending = false;
    QVariantList m_showcase;
    QList<CatalogApp> m_showcaseApps;
    QString m_picksCache;
    QString m_picksUrl; // empty: nothing is fetched (the app sets it; tests do not)
    SteamDescriptions *m_descriptions = nullptr;
    QHash<QString, QVariantMap> m_reviews;
    // installedKeyFor's lookup table, for the inventory it was built from. Used on the UI thread only.
    mutable std::shared_ptr<const SystemGraph> m_installedGraph;
    mutable QHash<QString, QString> m_installedIndex;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

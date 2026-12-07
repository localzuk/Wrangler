// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceReview.h"

#include "backends/games/GamesBackend.h"
#include "catalog/AppDetails.h"
#include "catalog/CatalogIndex.h"
#include "catalog/CatalogService.h"
#include "catalog/SnapCatalog.h"
#include "graph/SystemGraph.h"
#include "helper/AlpmOps.h"
#include "model/InstallController.h"
#include "model/ItemListModel.h"
#include "model/Preferences.h"

#include <QCollator>
#include <QFutureWatcher>
#include <QLocale>
#include <QtConcurrent>

#include <algorithm>

namespace Wrangler
{
// ---------------------------------------------------------------- finding an installed item from the catalogue

namespace
{
QString lookupKey(Source source, const QString &id)
{
    return QString::number(int(source)) + QLatin1Char(':') + id;
}

// AUR packages are native packages to pacman; a preference for "Native" covers both.
Source ranked(Source s)
{
    return s == Source::Aur ? Source::Native : s;
}
} // namespace

QHash<QString, QString> InstalledLookup::build(const SystemGraph &graph)
{
    QHash<QString, QString> index;
    for (int i = graph.nodeCount() - 1; i >= 0; --i) { // the first match wins, as a forward search would find
        const Item &it = graph.item(i);
        const QString key = ItemListModel::refKey(it.ref);
        switch (it.ref.source) {
        case Source::Native:
        case Source::Aur:
            index.insert(lookupKey(Source::Native, it.ref.id), key);
            break;
        case Source::Flatpak:
            index.insert(lookupKey(Source::Flatpak, it.ref.id.section(QLatin1Char('@'), 0, -2)), key);
            break;
        case Source::Snap:
            index.insert(lookupKey(Source::Snap, it.ref.id), key);
            break;
        case Source::AppImage:
            index.insert(lookupKey(Source::AppImage, CatalogIndex::normalise(it.name)), key);
            break;
        case Source::Game: {
            const GamesBackend::Parsed p = GamesBackend::parseItemId(it.ref.id);
            if (p.launcher == QLatin1String("steam")) {
                index.insert(lookupKey(Source::Game, p.id), key);
            }
            break;
        }
        case Source::Container:
        case Source::Unmanaged:
            break; // neither is installed from a catalogue
        }
    }
    return index;
}

QString InstalledLookup::find(const QHash<QString, QString> &index, const CatalogEntry &e)
{
    switch (e.ref.source) {
    case Source::Native:
    case Source::Aur:
        return index.value(lookupKey(Source::Native, e.ref.id));
    case Source::AppImage:
        return index.value(lookupKey(Source::AppImage, CatalogIndex::normalise(e.name)));
    case Source::Flatpak:
    case Source::Snap:
    case Source::Game:
        return index.value(lookupKey(e.ref.source, e.ref.id));
    case Source::Container:
    case Source::Unmanaged:
        break;
    }
    return {};
}

// ---------------------------------------------------------------- the scan

namespace
{
// The catalogue entry for an installed item, or one made from what the item says about itself (an AUR package, an
// AppImage, a snap the store was never asked about), so related() can still find the app by id or name.
CatalogEntry probeFor(const Item &it, const CatalogIndex &index, bool *inCatalog)
{
    CatalogEntry e;
    switch (it.ref.source) {
    case Source::Native:
        e = index.find(Source::Native, it.ref.id);
        break;
    case Source::Flatpak:
        e = index.find(Source::Flatpak, it.ref.id.section(QLatin1Char('@'), 0, -2));
        break;
    case Source::Snap:
        e = index.find(Source::Snap, it.ref.id);
        break;
    default:
        break;
    }
    *inCatalog = !e.ref.id.isEmpty();
    if (e.ref.id.isEmpty()) {
        e.ref = it.ref;
        if (it.ref.source == Source::Flatpak) {
            e.ref.id = it.ref.id.section(QLatin1Char('@'), 0, -2);
        }
        e.name = it.name;
        e.appstreamId = it.appstreamId;
        e.version = it.version;
        e.categories = it.desktopCategories;
    }
    return e;
}

QString cleanAppId(const QString &id)
{
    QString c = id.trimmed().toLower();
    if (c.endsWith(QLatin1String(".desktop"))) {
        c.chop(8);
    }
    return c;
}

// The strongest evidence that two entries are one app; see Finding::matchedBy.
QString evidence(const CatalogEntry &a, const CatalogEntry &b, double confidence)
{
    if (!a.appstreamId.isEmpty() && cleanAppId(a.appstreamId) == cleanAppId(b.appstreamId)) {
        return QStringLiteral("appstream");
    }
    if (!a.launchable.isEmpty() && cleanAppId(a.launchable) == cleanAppId(b.launchable)) {
        return QStringLiteral("launcher");
    }
    return confidence < 1.0 ? QStringLiteral("name") : QStringLiteral("catalogue");
}

// Can the bulk switch install this entry without a step only the user can take?
bool switchable(const CatalogEntry &e)
{
    switch (e.ref.source) {
    case Source::Native:
    case Source::Flatpak:
    case Source::Snap:
        return true;
    case Source::AppImage:
        return !e.url.isEmpty(); // a hub entry that says where to download it
    case Source::Aur:            // built from a recipe the user has to read first, in a terminal
    case Source::Game:
    case Source::Container:
    case Source::Unmanaged:
        break;
    }
    return false;
}
} // namespace

QList<SourceAudit::Finding> SourceAudit::scan(const SystemGraph &graph, const CatalogIndex &index,
                                              const Options &options)
{
    QList<Finding> out;
    const QHash<QString, QString> installed = InstalledLookup::build(graph);
    const Matcher matcher(options.snapMap, options.overrides);
    QSet<QString> seenApps;
    for (int i = 0; i < graph.nodeCount(); ++i) {
        const Item &it = graph.item(i);
        if (it.kind != Kind::Application) {
            continue; // only what a person chose to run; libraries and runtimes follow their apps
        }
        switch (it.ref.source) {
        case Source::Native:
        case Source::Aur:
        case Source::Flatpak:
        case Source::Snap:
        case Source::AppImage:
            break;
        default:
            continue;
        }
        const QString itemKey = ItemListModel::refKey(it.ref);
        bool inCatalog = false;
        const CatalogEntry probe = probeFor(it, index, &inCatalog);
        QList<CatalogEntry> candidates = index.related(probe);
        if (std::none_of(candidates.cbegin(), candidates.cend(),
                         [&](const CatalogEntry &c) { return c.key() == probe.key(); })) {
            candidates.prepend(probe);
        }
        if (candidates.size() < 2) {
            continue; // nowhere else to get it from
        }
        const QList<CatalogApp> apps = matcher.group(candidates);
        const auto app = std::find_if(apps.cbegin(), apps.cend(), [&](const CatalogApp &a) {
            return std::any_of(a.members.cbegin(), a.members.cend(),
                               [&](const CatalogEntry &m) { return m.key() == probe.key(); });
        });
        if (app == apps.cend() || app->members.size() < 2) {
            continue;
        }
        const QStringList categories = app->categories.isEmpty() ? it.desktopCategories : app->categories;
        const QList<Source> order = options.orderFor ? options.orderFor(categories) : QList<Source>{};
        auto rankOf = [&](Source s) -> int {
            const Source r = ranked(s);
            if (!(options.enabledMask & (1u << int(r)))) {
                return int(order.size()) + 1; // switched off in Settings: below everything that is on
            }
            const int at = int(order.indexOf(r));
            return at < 0 ? int(order.size()) : at;
        };
        // Another installed copy ranked at least as well: this one is a duplicate. Ranked better, it is what is left
        // over from a switch (or two installs): listed, so the old copy can go. Ranked the same, it is not this
        // list's business.
        const int ownRank = rankOf(it.ref.source);
        const CatalogEntry *target = nullptr;
        int targetRank = ownRank;
        bool sameRankInstalled = false;
        for (const CatalogEntry &m : app->members) {
            const QString k = InstalledLookup::find(installed, m);
            if (k.isEmpty() || k == itemKey) {
                continue;
            }
            const int rank = rankOf(m.ref.source);
            if (rank < targetRank) {
                targetRank = rank;
                target = &m;
            } else if (rank == ownRank) {
                sameRankInstalled = true;
            }
        }
        const bool leftover = target != nullptr;
        if (!leftover && sameRankInstalled) {
            continue;
        }
        // Otherwise the best-ranked source that offers a copy which can be installed from here, and is switched on.
        for (const CatalogEntry &m : app->members) {
            if (leftover) {
                break;
            }
            const Source r = ranked(m.ref.source);
            if (!switchable(m) || !(options.enabledMask & (1u << int(r))) ||
                !InstalledLookup::find(installed, m).isEmpty()) {
                continue;
            }
            const int rank = rankOf(m.ref.source);
            if (rank < targetRank) {
                targetRank = rank;
                target = &m;
            }
        }
        if (!target || seenApps.contains(app->key + QLatin1Char('|') + itemKey)) {
            continue;
        }
        seenApps.insert(app->key + QLatin1Char('|') + itemKey);
        Finding f;
        f.installedKey = itemKey;
        f.name = it.name.isEmpty() ? app->name : it.name;
        f.icon = it.icon.isEmpty() ? app->icon : it.icon;
        f.installedVersion = it.version;
        f.installedSource = it.ref.source;
        f.target = *target;
        f.installedEntry = probe;
        f.installedInCatalog = inCatalog;
        f.appKey = app->key;
        f.categories = categories;
        f.order = order;
        f.categoryRule = options.hasCategoryRule && options.hasCategoryRule(categories);
        f.installedSourceOff = !(options.enabledMask & (1u << int(ranked(it.ref.source))));
        f.confidence = std::min(app->confidence.value(target->key(), 1.0), app->confidence.value(probe.key(), 1.0));
        // "1.328.0-43478" against "1.328.0-43478.43478": the same release written with an extra build suffix, which
        // vercmp would call older.
        const bool sameRelease = it.version.startsWith(target->version) || target->version.startsWith(it.version);
        f.olderTarget = !it.version.isEmpty() && !target->version.isEmpty() && !sameRelease &&
                        Alpm::versionCompare(target->version, it.version) < 0;
        f.unknownVersion = target->version.isEmpty();
        f.matchedBy = evidence(probe, *target, f.confidence);
        f.classic = target->ref.source == Source::Snap && target->confinement == QLatin1String("classic") && !leftover;
        f.unverified = target->ref.source == Source::AppImage && !leftover;
        f.leftover = leftover;
        out << f;
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(out.begin(), out.end(),
              [&](const Finding &a, const Finding &b) { return collator.compare(a.name, b.name) < 0; });
    return out;
}

QString SourceAudit::keepKey(const Finding &f)
{
    return f.installedKey + QLatin1Char('>') + Preferences::nameOf(f.target.ref.source);
}

// ---------------------------------------------------------------- the controller

SourceReview::SourceReview(CatalogService *catalog, ItemListModel *inventory, Preferences *prefs,
                           InstallController *installer, QObject *parent)
    : QObject(parent), m_catalog(catalog), m_inventory(inventory), m_prefs(prefs), m_installer(installer)
{
    connect(m_catalog, &CatalogService::statusChanged, this, &SourceReview::catalogChanged);
    // What is installed changed (a switch finished, say): a list shown before is out of date.
    connect(m_inventory, &ItemListModel::graphChanged, this, [this] {
        if (m_scanned || m_waiting) {
            scan();
        }
    });
    connect(m_catalog, &CatalogService::rebuilt, this, [this](bool ok) {
        if (ok && m_scanned) {
            scan();
        }
    });
}

bool SourceReview::catalogReady() const
{
    return m_catalog->status().ready;
}

bool SourceReview::dryRun() const
{
    return m_installer->dryRun();
}

int SourceReview::replaceCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(), [](const QVariant &v) {
        return v.toMap().value(QStringLiteral("choice")).toString() == QLatin1String("replace");
    }));
}

void SourceReview::scan()
{
    const auto graph = m_inventory->graph();
    if (!graph) {
        if (!m_waiting) {
            m_waiting = true; // the inventory is still being read: scanned as soon as it is there
            Q_EMIT scanningChanged();
        }
        return;
    }
    if (m_scanning) {
        m_rescan = true; // once this one is done: what it reads may already be out of date
        return;
    }
    m_waiting = false;
    m_scanning = true;
    Q_EMIT scanningChanged();
    SourceAudit::Options o;
    const Preferences *prefs = m_prefs;
    // The Preferences object lives on this thread: copy what the worker needs.
    QHash<QString, QList<Source>> orders;
    for (const QString &c : prefs->categoryOrders().keys()) {
        orders.insert(c, prefs->orderFor({c}));
    }
    const QList<Source> fallback = prefs->orderFor({});
    o.orderFor = [orders, fallback](const QStringList &cats) {
        for (const QString &c : cats) {
            if (orders.contains(c)) {
                return orders.value(c);
            }
        }
        return fallback;
    };
    o.hasCategoryRule = [orders](const QStringList &cats) {
        return std::any_of(cats.cbegin(), cats.cend(), [&](const QString &c) { return orders.contains(c); });
    };
    o.enabledMask = prefs->sourceMask();
    o.overrides = prefs->matchOverrides();
    const QString path = m_catalog->index().path();
    auto *w = new QFutureWatcher<QList<SourceAudit::Finding>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        const QList<SourceAudit::Finding> found = w->result();
        w->deleteLater();
        m_scanning = false;
        apply(found);
        Q_EMIT scanningChanged();
        if (m_rescan) {
            m_rescan = false;
            scan();
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([graph, path, o] {
        const CatalogIndex index(path);
        return SourceAudit::scan(*graph, index, o);
    })));
}

QString SourceReview::defaultChoice(const SourceAudit::Finding &f) const
{
    if (m_prefs->keptSources().contains(SourceAudit::keepKey(f))) {
        return QStringLiteral("keep");
    }
    // Anything that needs a second look starts as Keep: a guessed match, an older or unknown version, an unsandboxed
    // snap or an unverified download. The user can still mark it Replace.
    if (f.confidence < 1.0 || f.olderTarget || f.unknownVersion || f.classic || f.unverified) {
        return QStringLiteral("keep");
    }
    return QStringLiteral("replace");
}

QVariantMap SourceReview::toMap(const SourceAudit::Finding &f, const QString &choice) const
{
    QStringList notes;
    if (f.leftover) {
        notes << tr("The %1 copy is installed too. Replace removes this one and keeps that.")
                     .arg(sourceName(f.target.ref.source));
    }
    if (f.installedSourceOff) {
        notes << tr("%1 is switched off in Settings.").arg(Preferences::nameOf(f.installedSource));
    }
    if (f.confidence < 1.0) {
        notes << tr("Matched by name only: probably the same app, but check.");
    }
    if (f.olderTarget) {
        notes << tr("The %1 version (%2) is older than the one you have (%3).")
                     .arg(sourceName(f.target.ref.source), f.target.version, f.installedVersion);
    }
    if (f.unknownVersion) {
        notes << (f.installedVersion.isEmpty()
                      ? tr("Neither copy says which version it is, so they cannot be compared.")
                      : tr("The catalogue does not say which version the %1 copy is, so it cannot be compared with "
                           "yours (%2).")
                            .arg(sourceName(f.target.ref.source), f.installedVersion));
    }
    if (f.classic) {
        notes << tr("Classic snap: not sandboxed, it runs with the same access as you.");
    }
    if (f.unverified) {
        notes << tr("From the AppImageHub community catalogue, which nobody checks.");
    }
    QStringList orderNames;
    for (Source s : f.order) {
        orderNames << Preferences::nameOf(s);
    }
    return {{QStringLiteral("key"), f.installedKey},
            {QStringLiteral("name"), f.name},
            {QStringLiteral("icon"), f.icon},
            {QStringLiteral("from"), int(f.installedSource)},
            {QStringLiteral("fromName"), sourceName(f.installedSource)},
            {QStringLiteral("to"), int(f.target.ref.source)},
            {QStringLiteral("toName"), sourceName(f.target.ref.source)},
            {QStringLiteral("installedVersion"), f.installedVersion},
            {QStringLiteral("targetVersion"), f.target.version},
            {QStringLiteral("origin"), f.target.origin},
            {QStringLiteral("notes"), notes},
            {QStringLiteral("choice"), choice},
            {QStringLiteral("kept"), m_prefs->keptSources().contains(SourceAudit::keepKey(f))},
            {QStringLiteral("uncertain"), f.confidence < 1.0},
            {QStringLiteral("classic"), f.classic},
            {QStringLiteral("unverified"), f.unverified},
            {QStringLiteral("older"), f.olderTarget},
            {QStringLiteral("unknownVersion"), f.unknownVersion},
            {QStringLiteral("categoryRule"), f.categoryRule},
            {QStringLiteral("leftover"), f.leftover},
            {QStringLiteral("setAside"), m_setAside.contains(f.installedKey)},
            {QStringLiteral("orderText"), orderNames.join(QStringLiteral(" → "))}};
}

void SourceReview::apply(const QList<SourceAudit::Finding> &found)
{
    m_found = found;
    m_items.clear();
    QHash<QString, QString> choices;
    for (const SourceAudit::Finding &f : found) {
        const QString choice = m_choice.value(f.installedKey, defaultChoice(f));
        choices.insert(f.installedKey, m_choice.value(f.installedKey));
        m_items << toMap(f, choice);
    }
    // Forget clicks on apps no longer listed (switched, removed), so a later scan starts fresh for them.
    for (auto it = m_choice.begin(); it != m_choice.end();) {
        it = choices.contains(it.key()) ? std::next(it) : m_choice.erase(it);
    }
    m_scanned = true;
    Q_EMIT itemsChanged();
}

void SourceReview::setChoice(const QString &key, const QString &choice)
{
    if (choice != QLatin1String("replace") && choice != QLatin1String("keep")) {
        return;
    }
    for (int i = 0; i < m_found.size(); ++i) {
        const SourceAudit::Finding &f = m_found.at(i);
        if (f.installedKey != key) {
            continue;
        }
        m_choice.insert(key, choice);
        m_prefs->setKept(SourceAudit::keepKey(f), choice == QLatin1String("keep"));
        m_items[i] = toMap(f, choice);
        Q_EMIT itemsChanged();
        if (m_compare.value(QStringLiteral("key")).toString() == key) {
            m_compare[QStringLiteral("choice")] = choice;
            Q_EMIT comparisonChanged();
        }
        return;
    }
}

void SourceReview::setAll(const QString &choice)
{
    if (choice != QLatin1String("replace") && choice != QLatin1String("keep")) {
        return;
    }
    for (int i = 0; i < m_found.size(); ++i) {
        const SourceAudit::Finding &f = m_found.at(i);
        m_choice.insert(f.installedKey, choice);
        m_prefs->setKept(SourceAudit::keepKey(f), choice == QLatin1String("keep"));
        m_items[i] = toMap(f, choice);
    }
    Q_EMIT itemsChanged();
}

void SourceReview::review()
{
    QList<InstallController::SwitchRequest> requests;
    for (int i = 0; i < m_found.size(); ++i) {
        if (m_items.at(i).toMap().value(QStringLiteral("choice")).toString() == QLatin1String("replace")) {
            const SourceAudit::Finding &f = m_found.at(i);
            requests << InstallController::SwitchRequest{
                f.target,          f.installedKey,     f.name,
                f.installedSource, f.installedVersion, m_setAside.contains(f.installedKey),
                f.leftover};
        }
    }
    const int generation = ++m_planGeneration;
    m_plan = {};
    m_planning = !requests.isEmpty();
    Q_EMIT planChanged();
    if (requests.isEmpty()) {
        return;
    }
    m_installer->planSwitches(requests, [this, generation](const QVariantMap &plan) {
        if (generation != m_planGeneration) {
            return;
        }
        m_plan = plan;
        m_planning = false;
        Q_EMIT planChanged();
    });
}

void SourceReview::setSetAside(const QString &key, bool on)
{
    if (on == m_setAside.contains(key)) {
        return;
    }
    if (on) {
        m_setAside.insert(key);
    } else {
        m_setAside.remove(key);
    }
    review(); // which apps go in together depends on it: plan again
}

int SourceReview::replace(bool acceptClassic)
{
    if (m_planning || !m_plan.value(QStringLiteral("ok")).toBool()) {
        return 0;
    }
    const int id = m_installer->queueSwitches(acceptClassic);
    if (id != 0) {
        m_plan = {};
        Q_EMIT planChanged();
    }
    return id;
}
// ---------------------------------------------------------------- comparing one item's two copies

namespace
{
QString homepageOf(const AppDetails &d)
{
    for (const AppLink &l : d.links) {
        if (l.kind == QLatin1String("homepage")) {
            return l.url;
        }
    }
    return {};
}

// "https://www.krita.org/en/" and "http://krita.org/en" are the same place.
QString normalisedUrl(QString url)
{
    url = url.trimmed().toLower();
    for (const char *prefix : {"https://", "http://"}) {
        if (url.startsWith(QLatin1String(prefix))) {
            url.remove(0, int(qstrlen(prefix)));
        }
    }
    if (url.startsWith(QLatin1String("www."))) {
        url.remove(0, 4);
    }
    while (url.endsWith(QLatin1Char('/'))) {
        url.chop(1);
    }
    return url;
}

QString sandboxText(Source source, const QString &confinement)
{
    switch (source) {
    case Source::Flatpak:
        return QObject::tr("Sandboxed (Flatpak): only the access it asks for");
    case Source::Snap:
        return confinement == QLatin1String("classic")
                   ? QObject::tr("Not sandboxed: a classic snap runs with the same access as you")
                   : QObject::tr("Sandboxed (snap, %1 confinement)")
                         .arg(confinement.isEmpty() ? QStringLiteral("strict") : confinement);
    case Source::AppImage:
        return QObject::tr("Not sandboxed unless you run it with firejail");
    default:
        return QObject::tr("Not sandboxed: it runs with the same access as you");
    }
}

QVariantMap row(const QString &label, const QString &a, const QString &b, const QString &state)
{
    return {{QStringLiteral("label"), label},
            {QStringLiteral("old"), a},
            {QStringLiteral("new"), b},
            {QStringLiteral("state"), state}};
}

// same / differs / missing (one side does not say), comparing as people would read them.
QString compareText(const QString &a, const QString &b)
{
    if (a.trimmed().isEmpty() || b.trimmed().isEmpty()) {
        return QStringLiteral("missing");
    }
    return a.trimmed().compare(b.trimmed(), Qt::CaseInsensitive) == 0 ? QStringLiteral("same")
                                                                      : QStringLiteral("differs");
}
} // namespace

const SourceAudit::Finding *SourceReview::finding(const QString &key) const
{
    for (const SourceAudit::Finding &f : m_found) {
        if (f.installedKey == key) {
            return &f;
        }
    }
    return nullptr;
}

void SourceReview::compare(const QString &key)
{
    const SourceAudit::Finding *f = finding(key);
    const int generation = ++m_compareGeneration;
    m_compare.clear();
    if (!f) {
        Q_EMIT comparisonChanged();
        return;
    }
    const QVariantMap item = m_inventory->details(key);
    const CatalogEntry &had = f->installedEntry;
    const CatalogEntry &to = f->target;
    const QString oldId = item.value(QStringLiteral("appstreamId")).toString().isEmpty()
                              ? had.appstreamId
                              : item.value(QStringLiteral("appstreamId")).toString();
    QVariantMap oldSide{{QStringLiteral("source"), int(f->installedSource)},
                        {QStringLiteral("sourceName"), sourceName(f->installedSource)},
                        {QStringLiteral("name"), item.value(QStringLiteral("name"), f->name)},
                        {QStringLiteral("icon"), f->icon},
                        {QStringLiteral("version"), f->installedVersion},
                        {QStringLiteral("summary"), item.value(QStringLiteral("summary")).toString().isEmpty()
                                                        ? had.summary
                                                        : item.value(QStringLiteral("summary")).toString()},
                        {QStringLiteral("appstreamId"), oldId},
                        {QStringLiteral("launchable"), had.launchable},
                        {QStringLiteral("publisher"), had.publisher},
                        {QStringLiteral("license"), had.license},
                        {QStringLiteral("origin"), item.value(QStringLiteral("origin")).toString().isEmpty()
                                                       ? had.origin
                                                       : item.value(QStringLiteral("origin")).toString()},
                        {QStringLiteral("path"), item.value(QStringLiteral("path"))},
                        {QStringLiteral("size"), item.value(QStringLiteral("installedSize"))},
                        {QStringLiteral("sandbox"),
                         sandboxText(f->installedSource, item.value(QStringLiteral("confinement")).toString())},
                        {QStringLiteral("inCatalog"), f->installedInCatalog}};
    QVariantMap newSide{{QStringLiteral("source"), int(to.ref.source)},
                        {QStringLiteral("sourceName"), sourceName(to.ref.source)},
                        {QStringLiteral("name"), to.name},
                        {QStringLiteral("icon"), to.icon},
                        {QStringLiteral("version"), to.version},
                        {QStringLiteral("summary"), to.summary},
                        {QStringLiteral("appstreamId"), to.appstreamId},
                        {QStringLiteral("launchable"), to.launchable},
                        {QStringLiteral("publisher"), to.publisher},
                        {QStringLiteral("license"), to.license},
                        {QStringLiteral("origin"), to.origin},
                        {QStringLiteral("ref"), to.ref.id},
                        {QStringLiteral("size"), to.installedSize},
                        {QStringLiteral("downloadSize"), to.downloadSize},
                        {QStringLiteral("sandbox"), sandboxText(to.ref.source, to.confinement)}};
    QString matchText;
    if (f->matchedBy == QLatin1String("appstream")) {
        matchText = tr("The same app: both copies declare the AppStream id %1.").arg(to.appstreamId);
    } else if (f->matchedBy == QLatin1String("launcher")) {
        matchText = tr("The same app: both copies install the same launcher, %1.").arg(to.launchable);
    } else if (f->matchedBy == QLatin1String("name")) {
        matchText = tr("Matched by name only. Nothing else ties these two together, so check that the developer, "
                       "homepage and description below agree before you switch.");
    } else {
        matchText = tr("Matched by Wrangler's list of apps known under different names in each source, or a match "
                       "you made yourself. Check the details below.");
    }
    m_compare = {{QStringLiteral("key"), key},
                 {QStringLiteral("name"), f->name},
                 {QStringLiteral("matchedBy"), f->matchedBy},
                 {QStringLiteral("matchText"), matchText},
                 {QStringLiteral("old"), oldSide},
                 {QStringLiteral("new"), newSide},
                 {QStringLiteral("removal"), m_installer->previewSwitch(key)},
                 {QStringLiteral("detailsLoaded"), false},
                 {QStringLiteral("planLoaded"), false}};
    buildCompareRows();
    Q_EMIT comparisonChanged();

    // The long descriptions, developers and homepages: from the catalogue's AppStream data, read off this thread. A
    // snap has none there: the installed one is described by snapd's own record (no network), the store one by the
    // store, and only when the user lets Wrangler ask it. A package with no AppStream data still has pacman's URL.
    const QString path = m_catalog->index().path();
    const QString newId = to.appstreamId;
    const Source oldSource = f->installedSource, newSource = to.ref.source;
    const QString oldSnap = oldSource == Source::Snap ? f->installedKey.section(QLatin1Char(':'), 1) : QString();
    const QString newSnap = newSource == Source::Snap ? to.ref.id : QString();
    const bool askStore = m_prefs->allowSnapStore();
    const QString oldUrl = oldSource == Source::Native ? had.url : QString();
    const QString newUrl = newSource == Source::Native ? to.url : QString();
    auto *w = new QFutureWatcher<QPair<AppDetails, AppDetails>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, generation, oldUrl, newUrl] {
        const auto [a, b] = w->result();
        w->deleteLater();
        if (generation != m_compareGeneration) {
            return;
        }
        QVariantMap o = m_compare.value(QStringLiteral("old")).toMap(),
                    n = m_compare.value(QStringLiteral("new")).toMap();
        o[QStringLiteral("developer")] = a.developer;
        o[QStringLiteral("homepage")] = homepageOf(a).isEmpty() ? oldUrl : homepageOf(a);
        o[QStringLiteral("description")] = appStreamDescriptionToRichText(a.description);
        n[QStringLiteral("developer")] = b.developer;
        n[QStringLiteral("homepage")] = homepageOf(b).isEmpty() ? newUrl : homepageOf(b);
        n[QStringLiteral("description")] = appStreamDescriptionToRichText(b.description);
        m_compare[QStringLiteral("old")] = o;
        m_compare[QStringLiteral("new")] = n;
        m_compare[QStringLiteral("detailsLoaded")] = true;
        buildCompareRows();
        Q_EMIT comparisonChanged();
    });
    w->setFuture(m_work.track(QtConcurrent::run([path, oldId, newId, oldSource, newSource, oldSnap, newSnap, askStore] {
        const CatalogIndex index(path);
        const QString socket = QStringLiteral("/run/snapd.socket");
        const AppDetails a = !oldSnap.isEmpty() ? installedSnapDetails(socket, oldSnap)
                             : oldId.isEmpty()  ? AppDetails{}
                                                : index.details(oldId, oldSource == Source::Flatpak);
        const AppDetails b = !newSnap.isEmpty() ? (askStore ? snapDetails(socket, newSnap) : AppDetails{})
                             : newId.isEmpty()  ? AppDetails{}
                                                : index.details(newId, newSource == Source::Flatpak);
        return qMakePair(a, b);
    })));

    // What installing the new copy would really do, worked out by its package manager. A copy that is installed
    // already has nothing to plan.
    if (f->leftover) {
        m_compare[QStringLiteral("plan")] =
            QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("leftover"), true}};
        m_compare[QStringLiteral("planLoaded")] = true;
        m_compare[QStringLiteral("leftover")] = true;
        Q_EMIT comparisonChanged();
        return;
    }
    m_installer->planEntry(to, [this, generation](const QVariantMap &plan) {
        if (generation != m_compareGeneration) {
            return;
        }
        m_compare[QStringLiteral("plan")] = plan;
        m_compare[QStringLiteral("planLoaded")] = true;
        QVariantMap n = m_compare.value(QStringLiteral("new")).toMap();
        const QString sandbox = plan.value(QStringLiteral("sandbox")).toMap().value(QStringLiteral("text")).toString();
        if (!sandbox.isEmpty()) {
            n[QStringLiteral("sandbox")] = sandbox;
        }
        m_compare[QStringLiteral("new")] = n;
        buildCompareRows();
        Q_EMIT comparisonChanged();
    });
}

void SourceReview::buildCompareRows()
{
    const QVariantMap o = m_compare.value(QStringLiteral("old")).toMap(),
                      n = m_compare.value(QStringLiteral("new")).toMap();
    auto text = [](const QVariantMap &m, const char *k) { return m.value(QLatin1String(k)).toString(); };
    QVariantList rows;
    rows << row(tr("Name"), text(o, "name"), text(n, "name"), compareText(text(o, "name"), text(n, "name")));
    rows << row(tr("AppStream id"), text(o, "appstreamId"), text(n, "appstreamId"),
                compareText(cleanAppId(text(o, "appstreamId")), cleanAppId(text(n, "appstreamId"))));
    rows << row(tr("Launcher"), text(o, "launchable"), text(n, "launchable"),
                compareText(cleanAppId(text(o, "launchable")), cleanAppId(text(n, "launchable"))));
    const QString od = text(o, "developer").isEmpty() ? text(o, "publisher") : text(o, "developer");
    const QString nd = text(n, "developer").isEmpty() ? text(n, "publisher") : text(n, "developer");
    rows << row(tr("Developer"), od, nd, compareText(od, nd));
    rows << row(tr("Homepage"), text(o, "homepage"), text(n, "homepage"),
                compareText(normalisedUrl(text(o, "homepage")), normalisedUrl(text(n, "homepage"))));
    rows << row(tr("Summary"), text(o, "summary"), text(n, "summary"),
                compareText(text(o, "summary"), text(n, "summary")));
    rows << row(tr("Licence"), text(o, "license"), text(n, "license"),
                compareText(text(o, "license"), text(n, "license")));
    // Versions: the same release written two ways counts as the same.
    const QString ov = text(o, "version"), nv = text(n, "version");
    QString vstate = QStringLiteral("missing");
    if (!ov.isEmpty() && !nv.isEmpty()) {
        vstate = (ov.startsWith(nv) || nv.startsWith(ov)) ? QStringLiteral("same")
                 : Alpm::versionCompare(nv, ov) < 0       ? QStringLiteral("older")
                                                          : QStringLiteral("newer");
    }
    rows << row(tr("Version"), ov, nv, vstate);
    rows << row(tr("Comes from"), text(o, "origin"), text(n, "origin"), QStringLiteral("info"));
    rows << row(tr("Sandbox"), text(o, "sandbox"), text(n, "sandbox"), QStringLiteral("info"));
    const qint64 os = o.value(QStringLiteral("size")).toLongLong(), ns = n.value(QStringLiteral("size")).toLongLong();
    const QLocale locale;
    rows << row(tr("Size installed"), os > 0 ? locale.formattedDataSize(os) : QString(),
                ns > 0 ? locale.formattedDataSize(ns) : QString(), QStringLiteral("info"));
    m_compare[QStringLiteral("rows")] = rows;
    // How many of the identifying facts agree, and how many disagree, for the summary at the top.
    int same = 0, differs = 0;
    for (const QVariant &r : std::as_const(rows)) {
        const QString st = r.toMap().value(QStringLiteral("state")).toString();
        same += st == QLatin1String("same");
        differs += st == QLatin1String("differs");
    }
    m_compare[QStringLiteral("sameCount")] = same;
    m_compare[QStringLiteral("differsCount")] = differs;
    // The current choice, so the page shows it.
    for (const QVariant &v : std::as_const(m_items)) {
        if (v.toMap().value(QStringLiteral("key")) == m_compare.value(QStringLiteral("key"))) {
            m_compare[QStringLiteral("choice")] = v.toMap().value(QStringLiteral("choice"));
        }
    }
}

} // namespace Wrangler

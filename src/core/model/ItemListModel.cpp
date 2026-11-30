// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/ItemListModel.h"

#include "backends/containers/ContainerBackend.h"
#include "backends/flatpak/FlatpakPermissions.h"
#include "backends/games/GamesBackend.h"
#include "categorise/Categoriser.h"
#include "graph/AppEntities.h"

#include <QMap>
#include <QMetaEnum>
#include <QSet>

#include <algorithm>

namespace Wrangler
{
namespace
{
// A game is labelled with the launcher that manages it ("Steam"), not with the generic "Games".
QString shownSource(const Item &i)
{
    return (i.ref.source == Source::Game || i.ref.source == Source::Container) && !i.origin.isEmpty()
               ? i.origin
               : sourceName(i.ref.source);
}
} // namespace

ItemListModel::ItemListModel(QObject *parent) : QAbstractListModel(parent) {}

void ItemListModel::setBackend(Backend *backend)
{
    m_backend = backend;
}

void ItemListModel::reload()
{
    if (!m_backend || m_loading) {
        return;
    }
    m_loading = true;
    Q_EMIT loadingChanged();

    // Sorting and the graph (dominators over a couple of thousand items) are worked out on a worker thread too.
    struct Loaded {
        QList<Item> items;
        std::shared_ptr<const SystemGraph> graph;
    };
    m_backend->loadInstalled()
        .then(QtFuture::Launch::Async,
              [](Inventory inv) {
                  std::ranges::sort(inv.items, [](const Item &a, const Item &b) {
                      return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                  });
                  Loaded l;
                  l.graph = std::make_shared<const SystemGraph>(SystemGraph::build(inv)); // sorted: node N == row N
                  l.items = std::move(inv.items);
                  return l;
              })
        .then(this, [this](Loaded loaded) {
            m_graph = std::move(loaded.graph);
            beginResetModel();
            m_items = std::move(loaded.items);
            m_rowByKey.clear();
            for (int i = 0; i < m_items.size(); ++i) {
                m_rowByKey.insert(refKey(m_items.at(i).ref), i);
            }
            endResetModel();
            m_loading = false;
            Q_EMIT graphChanged();
            Q_EMIT countChanged();
            Q_EMIT loadingChanged();
        });
}

int ItemListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant ItemListModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const Item &i = m_items.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return i.name;
    case VersionRole:
        return i.version;
    case SummaryRole:
        return i.summary;
    case SourceRole:
        return int(i.ref.source);
    case SourceNameRole:
        return shownSource(i);
    case KindRole:
        return int(i.kind);
    case KindNameRole:
        return kindName(i.kind);
    case InstalledSizeRole:
        return i.installedSize;
    case ExplicitRole:
        return i.explicitlyInstalled;
    case OriginRole:
        return i.origin;
    case RefKeyRole:
        return refKey(i.ref);
    case CategoryRole:
        return i.category;
    case CategoryReasonRole:
        return i.categoryReason;
    case DuplicateRole:
        return i.duplicate;
    case DuplicateNoteRole:
        return i.duplicateNote;
    case AppStreamIdRole:
        return i.appstreamId;
    case ExclusiveSizeRole:
        return m_graph ? m_graph->exclusiveSize(index.row()) : i.installedSize;
    case ExclusiveCountRole:
        return m_graph ? m_graph->exclusiveCount(index.row()) : 1;
    case IconRole:
        return i.icon;
    case SteamAppIdRole:
        return i.steamAppId;
    case PlatformRole:
        return i.platform;
    case OrphanRole:
        return m_graph && m_graph->isOrphan(index.row());
    }
    return {};
}

QHash<int, QByteArray> ItemListModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {VersionRole, "version"},
        {SummaryRole, "summary"},
        {SourceRole, "source"},
        {SourceNameRole, "sourceName"},
        {KindRole, "kind"},
        {KindNameRole, "kindName"},
        {InstalledSizeRole, "installedSize"},
        {ExplicitRole, "explicitlyInstalled"},
        {OriginRole, "origin"},
        {RefKeyRole, "refKey"},
        {CategoryRole, "category"},
        {CategoryReasonRole, "categoryReason"},
        {DuplicateRole, "duplicate"},
        {DuplicateNoteRole, "duplicateNote"},
        {AppStreamIdRole, "appstreamId"},
        {ExclusiveSizeRole, "exclusiveSize"},
        {ExclusiveCountRole, "exclusiveCount"},
        {OrphanRole, "orphan"},
        {IconRole, "appIcon"},
        {SteamAppIdRole, "steamAppId"},
        {PlatformRole, "gamePlatform"},
    };
}

QString ItemListModel::refKey(const ItemRef &ref)
{
    return QString::number(int(ref.source)) + QLatin1Char(':') + ref.id;
}

QString ItemListModel::findKeyByName(const QString &name) const
{
    for (const Item &i : m_items) {
        if (i.name.compare(name, Qt::CaseInsensitive) == 0) {
            return refKey(i.ref);
        }
    }
    return {};
}

ItemRef ItemListModel::itemRef(const QString &key) const
{
    const auto it = m_rowByKey.constFind(key);
    return it == m_rowByKey.constEnd() ? ItemRef{} : m_items.at(*it).ref;
}

QVariantList ItemListModel::sourceStats() const
{
    struct Stat {
        int count = 0;
        int explicitCount = 0;
        int duplicates = 0;
        qint64 size = 0;
    };
    QMap<int, Stat> stats;
    for (const Item &i : m_items) {
        Stat &s = stats[int(i.ref.source)];
        ++s.count;
        s.explicitCount += i.explicitlyInstalled;
        s.duplicates += i.duplicate;
        s.size += i.installedSize;
    }
    QVariantList out;
    for (auto it = stats.cbegin(); it != stats.cend(); ++it) {
        out.append(QVariantMap{{QStringLiteral("source"), it.key()},
                               {QStringLiteral("sourceName"), sourceName(static_cast<Source>(it.key()))},
                               {QStringLiteral("count"), it->count},
                               {QStringLiteral("explicitCount"), it->explicitCount},
                               {QStringLiteral("duplicates"), it->duplicates},
                               {QStringLiteral("size"), it->size}});
    }
    return out;
}

int ItemListModel::duplicateCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(), [](const Item &i) { return i.duplicate; }));
}

QVariantMap ItemListModel::details(const QString &key) const
{
    const auto it = m_rowByKey.constFind(key);
    if (it == m_rowByKey.constEnd()) {
        return {};
    }
    const Item &i = m_items.at(*it);
    QVariantMap fp;
    if (m_graph && *it < m_graph->nodeCount()) {
        const SystemGraph::Footprint f = m_graph->footprint(*it);
        fp = {{QStringLiteral("exclusiveSize"), f.exclusiveSize},
              {QStringLiteral("exclusiveCount"), f.exclusiveCount},
              {QStringLiteral("reachableCount"), f.reachableCount},
              {QStringLiteral("sharedCount"), f.sharedCount},
              {QStringLiteral("sharedSize"), f.sharedSize},
              {QStringLiteral("orphan"), m_graph->isOrphan(*it)},
              {QStringLiteral("optionalOnly"), m_graph->keptByOptionalOnly(*it)}};
    }
    QVariantMap base = {{QStringLiteral("refKey"), key},
                        {QStringLiteral("id"), i.ref.id},
                        {QStringLiteral("name"), i.name},
                        {QStringLiteral("version"), i.version},
                        {QStringLiteral("summary"), i.summary},
                        {QStringLiteral("icon"), i.icon},
                        {QStringLiteral("kind"), int(i.kind)},
                        {QStringLiteral("source"), int(i.ref.source)},
                        {QStringLiteral("sourceName"), shownSource(i)},
                        {QStringLiteral("kindName"), kindName(i.kind)},
                        {QStringLiteral("kindKey"), Categoriser::kindKey(i.kind)},
                        {QStringLiteral("category"), i.category},
                        {QStringLiteral("categoryReason"), i.categoryReason},
                        {QStringLiteral("installedSize"), i.installedSize},
                        {QStringLiteral("explicit"), i.explicitlyInstalled},
                        {QStringLiteral("origin"), i.origin},
                        {QStringLiteral("groups"), i.groups.join(QLatin1String(", "))},
                        {QStringLiteral("path"), i.path},
                        {QStringLiteral("sha256"), i.sha256},
                        {QStringLiteral("confinement"), i.confinement},
                        {QStringLiteral("appstreamId"), i.appstreamId},
                        {QStringLiteral("steamAppId"), i.steamAppId},
                        {QStringLiteral("steamAppIdFrom"), i.steamAppIdFrom},
                        {QStringLiteral("gamePlatform"), i.platform},
                        {QStringLiteral("duplicate"), i.duplicate},
                        {QStringLiteral("duplicateNote"), i.duplicateNote}};
    for (auto f = fp.cbegin(); f != fp.cend(); ++f) {
        base.insert(f.key(), f.value());
    }
    if (i.ref.source == Source::Game) {
        // What the Modify button needs to open the launcher that manages this one.
        const GamesBackend::Parsed g = GamesBackend::parseItemId(i.ref.id);
        base.insert(QStringLiteral("launcher"), g.launcher);
        base.insert(QStringLiteral("gameId"), g.id);
        base.insert(QStringLiteral("flatpakLauncher"), g.flatpak);
        // "", "flatpak" or "snap": which copy of the launcher manages this one.
        base.insert(QStringLiteral("launcherVariant"), g.flatpak ? QStringLiteral("flatpak")
                                                       : g.snap  ? QStringLiteral("snap")
                                                                 : QString());
    }
    if (i.ref.source == Source::Container) {
        // What the Remove button needs: which kind of thing this is.
        const ContainerBackend::Parsed c = ContainerBackend::parseItemId(i.ref.id);
        base.insert(QStringLiteral("containerKind"), c.kind);
        base.insert(QStringLiteral("containerEngine"), c.engine);
    }
    QVariantList others;
    for (const ItemRef &o : i.duplicateOthers) {
        const QString k = refKey(o);
        const auto row = m_rowByKey.constFind(k);
        if (row != m_rowByKey.constEnd()) {
            others.append(QVariantMap{{QStringLiteral("refKey"), k},
                                      {QStringLiteral("name"), m_items.at(*row).name},
                                      {QStringLiteral("sourceName"), sourceName(o.source)}});
        }
    }
    base.insert(QStringLiteral("duplicateOthers"), others);
    return base;
}

QStringList ItemListModel::filesFor(const QString &key) const
{
    const auto it = m_rowByKey.constFind(key);
    if (it == m_rowByKey.constEnd() || !m_backend) {
        return {};
    }
    return m_backend->files(m_items.at(*it));
}

bool ItemListModel::setOverride(const QString &key, const QString &kindKey, const QString &category)
{
    const auto it = m_rowByKey.constFind(key);
    if (it == m_rowByKey.constEnd() || category.trimmed().isEmpty()) {
        return false;
    }
    Item &item = m_items[*it];
    const Kind kind = Categoriser::kindFromKey(kindKey, item.kind);
    const QString file = m_overridesFile.isEmpty() ? Categoriser::defaultOverridesFile() : m_overridesFile;
    if (!Categoriser::writeOverride(file, item.ref, kind, category.trimmed())) {
        return false;
    }
    item.kind = kind;
    item.category = category.trimmed();
    item.categoryReason = QStringLiteral("user override");
    const QModelIndex idx = index(*it);
    Q_EMIT dataChanged(idx, idx);
    Q_EMIT overridesChanged();
    return true;
}

bool ItemListModel::clearOverride(const QString &key)
{
    const auto it = m_rowByKey.constFind(key);
    if (it == m_rowByKey.constEnd()) {
        return false;
    }
    const QString file = m_overridesFile.isEmpty() ? Categoriser::defaultOverridesFile() : m_overridesFile;
    if (!Categoriser::removeOverride(file, m_items.at(*it).ref)) {
        return false;
    }
    Q_EMIT overridesChanged();
    reload();
    return true;
}

QVariantList ItemListModel::kindChoices() const
{
    QVariantList out;
    const QMetaEnum me = QMetaEnum::fromType<Kind>();
    for (int i = 0; i < me.keyCount(); ++i) {
        out.append(QVariantMap{{QStringLiteral("key"), QString::fromLatin1(me.key(i))},
                               {QStringLiteral("name"), kindName(static_cast<Kind>(me.value(i)))}});
    }
    return out;
}

QStringList ItemListModel::categoryChoices() const
{
    QStringList out = Categoriser::taxonomy();
    QSet<QString> have(out.begin(), out.end());
    QStringList extra;
    for (const Item &i : m_items) {
        if (!i.category.isEmpty() && i.category != QLatin1String("Uncategorised") && !have.contains(i.category)) {
            have.insert(i.category);
            extra << i.category;
        }
    }
    extra.sort();
    return out + extra;
}

int ItemListModel::uncategorisedCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(),
                             [](const Item &i) { return i.category == QLatin1String("Uncategorised"); }));
}

QString ItemListModel::nextUncategorised(const QString &after) const
{
    const int start = m_rowByKey.value(after, -1);
    const int n = int(m_items.size());
    for (int step = 1; step <= n; ++step) {
        const Item &i = m_items.at((start + step) % n);
        if (i.category == QLatin1String("Uncategorised")) {
            return refKey(i.ref);
        }
    }
    return {};
}

QVariantMap ItemListModel::linkMap(const SystemGraph::Link &l) const
{
    const Item &t = m_graph->item(l.node);
    return {{QStringLiteral("key"), refKey(t.ref)},
            {QStringLiteral("name"), t.name},
            {QStringLiteral("version"), t.version},
            {QStringLiteral("source"), int(t.ref.source)},
            {QStringLiteral("sourceName"), shownSource(t)},
            {QStringLiteral("kindName"), kindName(t.kind)},
            {QStringLiteral("size"), t.installedSize},
            {QStringLiteral("optional"), l.type == EdgeType::OptDepends},
            {QStringLiteral("label"), l.label}};
}

QVariantList ItemListModel::whyChains(const QString &key) const
{
    QVariantList out;
    const auto it = m_rowByKey.constFind(key);
    if (!m_graph || it == m_rowByKey.constEnd()) {
        return out;
    }
    for (const QList<int> &chain : m_graph->whyChains(*it, 5)) {
        QVariantList c;
        for (int n : chain) {
            c.append(linkMap({n, EdgeType::Depends, {}}));
        }
        out.append(QVariant(c));
    }
    return out;
}

QVariantList ItemListModel::dependenciesOf(const QString &key) const
{
    QVariantList out;
    const auto it = m_rowByKey.constFind(key);
    if (m_graph && it != m_rowByKey.constEnd()) {
        for (const auto &l : m_graph->dependencies(*it)) {
            out.append(linkMap(l));
        }
    }
    return out;
}

QVariantList ItemListModel::dependentsOf(const QString &key) const
{
    QVariantList out;
    const auto it = m_rowByKey.constFind(key);
    if (m_graph && it != m_rowByKey.constEnd()) {
        for (const auto &l : m_graph->dependents(*it)) {
            out.append(linkMap(l));
        }
    }
    return out;
}

QVariantList ItemListModel::alsoInstalledAs(const QString &key) const
{
    QVariantList out;
    const auto it = m_rowByKey.constFind(key);
    if (!m_graph || it == m_rowByKey.constEnd()) {
        return out;
    }
    const ItemRef self = m_items.at(*it).ref;
    for (const AppEntity &e : crossSourceDuplicates(m_items)) {
        if (!e.members.contains(self)) {
            continue;
        }
        for (const ItemRef &m : e.members) {
            const int row = m_rowByKey.value(refKey(m), -1);
            if (m != self && row >= 0) {
                out.append(linkMap({row, EdgeType::Depends, {}}));
            }
        }
    }
    return out;
}

int ItemListModel::orphanCount() const
{
    return m_graph ? int(m_graph->orphans().size()) : 0;
}

qint64 ItemListModel::orphanSize() const
{
    qint64 sum = 0;
    if (m_graph) {
        for (int n : m_graph->orphans()) {
            sum += m_items.at(n).installedSize;
        }
    }
    return sum;
}

QVariantMap ItemListModel::mapTree(bool appsOnly, const QStringList &hiddenSources,
                                   const QStringList &hiddenCategories) const
{
    // source > category > item
    QMap<int, QMap<QString, QVariantList>> tree;
    for (const Item &i : m_items) {
        if (appsOnly && !i.explicitlyInstalled) {
            continue;
        }
        if (i.installedSize <= 0) {
            continue;
        }
        if (hiddenSources.contains(QString::number(int(i.ref.source))) ||
            hiddenCategories.contains(i.category.isEmpty() ? QStringLiteral("Uncategorised") : i.category)) {
            continue;
        }
        tree[int(i.ref.source)][i.category.isEmpty() ? QStringLiteral("Uncategorised") : i.category].append(
            QVariantMap{{QStringLiteral("name"), i.name},
                        {QStringLiteral("value"), double(i.installedSize)},
                        {QStringLiteral("key"), refKey(i.ref)},
                        {QStringLiteral("source"), int(i.ref.source)}});
    }
    QVariantList sources;
    for (auto s = tree.cbegin(); s != tree.cend(); ++s) {
        QVariantList cats;
        for (auto c = s->cbegin(); c != s->cend(); ++c) {
            double sum = 0;
            for (const QVariant &v : c.value()) {
                sum += v.toMap().value(QStringLiteral("value")).toDouble();
            }
            cats.append(QVariantMap{{QStringLiteral("name"), c.key()},
                                    {QStringLiteral("value"), sum},
                                    {QStringLiteral("children"), c.value()},
                                    {QStringLiteral("source"), s.key()}});
        }
        double sum = 0;
        for (const QVariant &v : cats) {
            sum += v.toMap().value(QStringLiteral("value")).toDouble();
        }
        sources.append(QVariantMap{{QStringLiteral("name"), sourceName(static_cast<Source>(s.key()))},
                                   {QStringLiteral("value"), sum},
                                   {QStringLiteral("children"), cats},
                                   {QStringLiteral("source"), s.key()}});
    }
    double total = 0;
    for (const QVariant &v : sources) {
        total += v.toMap().value(QStringLiteral("value")).toDouble();
    }
    return {{QStringLiteral("name"), QStringLiteral("All")},
            {QStringLiteral("value"), total},
            {QStringLiteral("children"), sources}};
}
} // namespace Wrangler

namespace Wrangler
{
QVariantList ItemListModel::mapFilters(bool appsOnly) const
{
    struct Total {
        double size = 0;
        int count = 0;
    };
    QMap<int, Total> sources;
    QMap<QString, Total> categories;
    for (const Item &i : m_items) {
        if ((appsOnly && !i.explicitlyInstalled) || i.installedSize <= 0) {
            continue;
        }
        Total &s = sources[int(i.ref.source)];
        s.size += double(i.installedSize);
        ++s.count;
        Total &c = categories[i.category.isEmpty() ? QStringLiteral("Uncategorised") : i.category];
        c.size += double(i.installedSize);
        ++c.count;
    }
    QVariantList out;
    for (auto it = sources.cbegin(); it != sources.cend(); ++it) {
        out.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("source")},
                               {QStringLiteral("id"), QString::number(it.key())},
                               {QStringLiteral("name"), sourceName(static_cast<Source>(it.key()))},
                               {QStringLiteral("size"), it->size},
                               {QStringLiteral("count"), it->count}});
    }
    for (auto it = categories.cbegin(); it != categories.cend(); ++it) {
        out.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("category")},
                               {QStringLiteral("id"), it.key()},
                               {QStringLiteral("name"), it.key()},
                               {QStringLiteral("size"), it->size},
                               {QStringLiteral("count"), it->count}});
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("size")).toDouble() > b.toMap().value(QStringLiteral("size")).toDouble();
    });
    return out;
}

QString ItemListModel::flatpakAppId(const QString &refKey) const
{
    const auto it = m_rowByKey.constFind(refKey);
    if (it == m_rowByKey.constEnd() || m_items.at(*it).ref.source != Source::Flatpak) {
        return {};
    }
    return FlatpakPermissions::appIdForItem(m_items.at(*it).ref.id);
}

bool ItemListModel::flatpakKcmAvailable() const
{
    return FlatpakPermissions::available();
}

bool ItemListModel::openFlatpakPermissions(const QString &refKey) const
{
    const QString id = flatpakAppId(refKey);
    return !id.isEmpty() && FlatpakPermissions::open(id);
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/Matcher.h"

#include "catalog/CatalogIndex.h"
#include "categorise/Yaml.h"

#include <QFile>
#include <QJsonObject>

namespace Wrangler
{
namespace
{
struct UnionFind {
    QList<int> parent;
    explicit UnionFind(int n)
    {
        for (int i = 0; i < n; ++i) {
            parent.append(i);
        }
    }
    int find(int x)
    {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }
    void unite(int a, int b) { parent[find(a)] = find(b); }
};

QString cleanId(QString id)
{
    id = id.toLower();
    if (id.endsWith(QLatin1String(".desktop"))) {
        id.chop(8);
    }
    return id;
}
} // namespace

bool CatalogApp::uncertain() const
{
    for (auto it = confidence.cbegin(); it != confidence.cend(); ++it) {
        if (it.value() < 1.0) {
            return true;
        }
    }
    return false;
}

Matcher::Matcher(const QHash<QString, QString> &snapMap, const Overrides &overrides)
    : m_snapMap(snapMap), m_overrides(overrides)
{
}

QHash<QString, QString> Matcher::defaultSnapMap()
{
    QHash<QString, QString> map;
    QFile f(QStringLiteral(":/wrangler/snap-appstream-map.yaml"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = parseYaml(f.readAll()).toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            map.insert(it.key(), it.value().toString());
        }
    }
    return map;
}

QList<CatalogApp> Matcher::group(const QList<CatalogEntry> &input) const
{
    QList<CatalogEntry> entries = input;
    // A snap that publishes no AppStream id borrows one from the curated map.
    for (CatalogEntry &e : entries) {
        if (e.ref.source == Source::Snap && e.appstreamId.isEmpty() && m_snapMap.contains(e.ref.id)) {
            e.appstreamId = m_snapMap.value(e.ref.id);
        }
    }
    const int n = int(entries.size());
    UnionFind uf(n);
    QHash<QString, int> byKey;
    for (int i = 0; i < n; ++i) {
        byKey.insert(entries.at(i).key(), i);
    }
    auto isolated = [&](int i) { return m_overrides.split.contains(entries.at(i).key()); };

    QHash<QString, int> byId, byLaunch, byName;
    QList<char> weak(n, 0);
    for (int i = 0; i < n; ++i) {
        if (isolated(i)) {
            continue;
        }
        const CatalogEntry &e = entries.at(i);
        const QString id = cleanId(e.appstreamId);
        if (!id.isEmpty()) {
            if (byId.contains(id)) {
                uf.unite(i, byId.value(id));
            } else {
                byId.insert(id, i);
            }
        }
        if (!e.launchable.isEmpty()) {
            const QString l = cleanId(e.launchable);
            if (byLaunch.contains(l)) {
                uf.unite(i, byLaunch.value(l));
            } else {
                byLaunch.insert(l, i);
            }
        }
    }
    // Weakest evidence last: same normalised name, unless both sides have AppStream ids that disagree.
    for (int i = 0; i < n; ++i) {
        if (isolated(i)) {
            continue;
        }
        const CatalogEntry &e = entries.at(i);
        const QString norm = CatalogIndex::normalise(e.name);
        // A launcher's game is never taken to be a package that happens to share its name ("Portal", say).
        if (norm.isEmpty() || e.ref.source == Source::Game) {
            continue;
        }
        if (!byName.contains(norm)) {
            byName.insert(norm, i);
            continue;
        }
        const int other = byName.value(norm);
        const CatalogEntry &o = entries.at(other);
        const bool conflicting =
            !e.appstreamId.isEmpty() && !o.appstreamId.isEmpty() && cleanId(e.appstreamId) != cleanId(o.appstreamId);
        const bool sameSource = (e.ref.source == o.ref.source) ||
                                (e.ref.source == Source::Aur && o.ref.source == Source::Native) ||
                                (e.ref.source == Source::Native && o.ref.source == Source::Aur);
        if (!conflicting && !sameSource && uf.find(i) != uf.find(other)) {
            uf.unite(i, other);
            weak[i] = weak[other] = 1;
        }
    }
    for (const auto &[a, b] : m_overrides.merge) {
        if (byKey.contains(a) && byKey.contains(b)) {
            uf.unite(byKey.value(a), byKey.value(b));
            weak[byKey.value(a)] = weak[byKey.value(b)] = 0; // the user said so
        }
    }

    // A weak link only counts when it is what joined the group, i.e. the members share no stronger evidence.
    QHash<int, QList<int>> groups;
    QList<int> order;
    for (int i = 0; i < n; ++i) {
        const int r = uf.find(i);
        if (!groups.contains(r)) {
            order.append(r);
        }
        groups[r].append(i);
    }
    QList<CatalogApp> out;
    for (int r : std::as_const(order)) {
        CatalogApp app;
        const QList<int> &members = groups.value(r);
        // Display data from the best member: real AppStream data first.
        int best = members.first();
        for (int m : members) {
            if (entries.at(m).hasAppData && !entries.at(best).hasAppData) {
                best = m;
            }
        }
        const CatalogEntry &b = entries.at(best);
        app.name = b.name;
        app.summary = b.summary;
        app.icon = b.icon;
        app.publisher = b.publisher;
        app.categories = b.categories;
        QString id;
        for (int m : members) {
            const CatalogEntry &e = entries.at(m);
            if (id.isEmpty() && !e.appstreamId.isEmpty()) {
                id = cleanId(e.appstreamId);
            }
            if (app.icon.isEmpty()) {
                app.icon = e.icon;
            }
            if (app.categories.isEmpty()) {
                app.categories = e.categories;
            }
            if (app.license.isEmpty()) {
                app.license = e.license;
            }
            if (app.appstreamId.isEmpty()) {
                app.appstreamId = cleanId(e.appstreamId);
            }
            if (e.ratingCount > app.ratingCount) {
                app.rating = e.rating;
                app.ratingCount = e.ratingCount;
            }
            if (e.installedSize > 0 && (app.size == 0 || e.installedSize < app.size)) {
                app.size = e.installedSize;
            }
            app.released = std::max(app.released, e.released);
            app.members.append(e);
            // Certain when the member shares a stronger key with another member; otherwise it rode in on the name.
            bool strong = members.size() == 1;
            for (int o : members) {
                if (o == m) {
                    continue;
                }
                const CatalogEntry &x = entries.at(o);
                if ((!e.appstreamId.isEmpty() && cleanId(e.appstreamId) == cleanId(x.appstreamId)) ||
                    (!e.launchable.isEmpty() && cleanId(e.launchable) == cleanId(x.launchable))) {
                    strong = true;
                }
            }
            app.confidence.insert(e.key(), strong || !weak.at(m) ? 1.0 : 0.6);
        }
        app.key = id.isEmpty() ? QStringLiteral("name:") + CatalogIndex::normalise(app.name) : id;
        out.append(app);
    }
    return out;
}
} // namespace Wrangler

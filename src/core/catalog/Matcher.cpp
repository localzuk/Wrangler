// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/Matcher.h"

#include "catalog/CatalogIndex.h"
#include "catalog/Homepage.h"
#include "categorise/Yaml.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>

namespace Wrangler
{
namespace
{
// Groups of entries, each knowing its members, so a join can first check the curated "apart" list.
struct UnionFind {
    QList<int> parent;
    QList<QList<int>> members;
    explicit UnionFind(int n)
    {
        for (int i = 0; i < n; ++i) {
            parent.append(i);
            members.append(QList<int>{i});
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
    void unite(int a, int b)
    {
        a = find(a);
        b = find(b);
        if (a != b) {
            parent[a] = b;
            members[b] += members[a];
            members[a].clear();
        }
    }
};

QString cleanId(QString id)
{
    id = id.trimmed().toLower();
    if (id.endsWith(QLatin1String(".desktop"))) {
        id.chop(8);
    }
    return id;
}

QByteArray resource(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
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

QString entrySelector(const CatalogEntry &e)
{
    QString name = e.ref.id;
    const char *prefix = "";
    switch (e.ref.source) {
    case Source::Native:
        prefix = "native";
        break;
    case Source::Aur:
        prefix = "aur";
        break;
    case Source::Flatpak:
        prefix = "flatpak";
        if (name.startsWith(QLatin1String("app/"))) {
            name = name.section(QLatin1Char('/'), 1, 1); // app/<id>/<arch>/<branch>
        }
        break;
    case Source::Snap:
        prefix = "snap";
        break;
    case Source::AppImage:
        prefix = "appimage";
        break;
    case Source::Game:
        prefix = "steam";
        break;
    case Source::Container:
        prefix = "container";
        break;
    case Source::Unmanaged:
        prefix = "unmanaged";
        break;
    }
    return QLatin1String(prefix) + QLatin1Char(':') + name;
}

Matcher::Curated Matcher::Curated::parse(const QByteArray &aliasesYaml, const QByteArray &apartYaml)
{
    Curated c;
    const QJsonValue aliases = parseYaml(aliasesYaml);
    if (aliases.isObject()) {
        const QJsonObject o = aliases.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            const QString from = cleanId(it.key()), to = cleanId(it.value().toString());
            if (!from.isEmpty() && !to.isEmpty() && from != to) {
                c.aliases.insert(from, to);
            }
        }
    }
    const QJsonValue apart = parseYaml(apartYaml);
    for (const QJsonValue &pair : apart.toArray()) {
        const QJsonArray p = pair.toArray();
        if (p.size() == 2) {
            const QString a = cleanId(p.at(0).toString()), b = cleanId(p.at(1).toString());
            if (!a.isEmpty() && !b.isEmpty() && a != b) {
                c.apart.append({a, b});
            }
        }
    }
    return c;
}

const Matcher::Curated &Matcher::Curated::shipped()
{
    static const Curated c = parse(resource(QStringLiteral(":/wrangler/app-aliases.yaml")),
                                   resource(QStringLiteral(":/wrangler/app-apart.yaml")));
    return c;
}

Matcher::Matcher(const QHash<QString, QString> &snapMap, const Overrides &overrides, const Curated &curated)
    : m_snapMap(snapMap), m_overrides(overrides), m_curated(curated)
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

    // What each entry is matched by: its AppStream id after the curated aliases, and its selector when an alias
    // points at it (for an entry with no AppStream id of its own).
    QSet<QString> aliasTargets;
    for (const QString &to : std::as_const(m_curated.aliases)) {
        aliasTargets.insert(to);
    }
    QList<QString> selector(n), id(n);
    QList<QStringList> keys(n);
    for (int i = 0; i < n; ++i) {
        const CatalogEntry &e = entries.at(i);
        selector[i] = entrySelector(e).toLower();
        const QString own = cleanId(e.appstreamId);
        id[i] = m_curated.aliases.value(selector[i], m_curated.aliases.value(own, own));
        if (!id[i].isEmpty()) {
            keys[i] << id[i];
        }
        if (aliasTargets.contains(selector[i]) && id[i] != selector[i]) {
            keys[i] << selector[i];
        }
    }

    // The curated "apart" pairs, as entry indices.
    QHash<int, QList<int>> apartOf;
    auto matching = [&](const QString &k) {
        QList<int> out;
        for (int i = 0; i < n; ++i) {
            if (selector.at(i) == k || id.at(i) == k || cleanId(entries.at(i).appstreamId) == k) {
                out << i;
            }
        }
        return out;
    };
    for (const auto &[x, y] : m_curated.apart) {
        const QList<int> as = matching(x), bs = matching(y);
        for (int a : as) {
            for (int b : bs) {
                if (a != b) {
                    apartOf[a] << b;
                    apartOf[b] << a;
                }
            }
        }
    }
    auto join = [&](int a, int b) {
        const int ra = uf.find(a), rb = uf.find(b);
        if (ra == rb) {
            return false;
        }
        for (int x : std::as_const(uf.members[ra])) {
            for (int y : apartOf.value(x)) {
                if (uf.find(y) == rb) {
                    return false;
                }
            }
        }
        uf.unite(a, b);
        return true;
    };

    QHash<QString, QList<int>> byId, byLaunch, byName;
    QList<char> weak(n, 0);
    for (int i = 0; i < n; ++i) {
        if (isolated(i)) {
            continue;
        }
        const CatalogEntry &e = entries.at(i);
        for (const QString &k : std::as_const(keys[i])) {
            for (int other : byId.value(k)) {
                join(i, other);
            }
            byId[k] << i;
        }
        if (!e.launchable.isEmpty()) {
            const QString l = cleanId(e.launchable);
            for (int other : byLaunch.value(l)) {
                join(i, other);
            }
            byLaunch[l] << i;
        }
    }
    // The AppStream ids a group's members state, after the aliases.
    auto groupIds = [&](int x) {
        QSet<QString> out;
        for (int m : std::as_const(uf.members[uf.find(x)])) {
            if (!id.at(m).isEmpty()) {
                out.insert(id.at(m));
            }
        }
        return out;
    };
    // Weaker evidence last: the same normalised name. It joins two groups unless they state AppStream ids that
    // disagree; then only when the two entries also give the same homepage.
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
        for (int other : byName.value(norm)) {
            const CatalogEntry &o = entries.at(other);
            const bool sameSource = (e.ref.source == o.ref.source) ||
                                    (e.ref.source == Source::Aur && o.ref.source == Source::Native) ||
                                    (e.ref.source == Source::Native && o.ref.source == Source::Aur);
            if (sameSource || uf.find(i) == uf.find(other)) {
                continue;
            }
            const QSet<QString> mine = groupIds(i), theirs = groupIds(other);
            const bool conflicting = !mine.isEmpty() && !theirs.isEmpty() && !mine.intersects(theirs);
            if (conflicting && !sameHomepage(e.homepage, o.homepage)) {
                continue;
            }
            if (join(i, other)) {
                weak[i] = weak[other] = 1;
            }
        }
        byName[norm] << i;
    }
    for (const auto &[a, b] : m_overrides.merge) {
        if (byKey.contains(a) && byKey.contains(b)) {
            uf.unite(byKey.value(a), byKey.value(b)); // the user said so, whatever the curated lists say
            weak[byKey.value(a)] = weak[byKey.value(b)] = 0;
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
        QString key;
        for (int m : members) {
            const CatalogEntry &e = entries.at(m);
            if (key.isEmpty() && !keys.at(m).isEmpty()) {
                key = keys.at(m).first();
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
                bool sharedKey = false;
                for (const QString &k : keys.at(m)) {
                    sharedKey = sharedKey || keys.at(o).contains(k);
                }
                if (sharedKey || (!e.launchable.isEmpty() && cleanId(e.launchable) == cleanId(x.launchable))) {
                    strong = true;
                }
            }
            app.confidence.insert(e.key(), strong || !weak.at(m) ? 1.0 : 0.6);
        }
        app.key = key.isEmpty() ? QStringLiteral("name:") + CatalogIndex::normalise(app.name) : key;
        out.append(app);
    }
    return out;
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/AppEntities.h"

#include <QSet>

namespace Wrangler
{
namespace
{
QString normalisedName(const QString &name)
{
    QString n = name.toLower();
    n.remove(QLatin1Char(' ')).remove(QLatin1Char('-')).remove(QLatin1Char('_'));
    return n;
}

QString appKey(const Item &it)
{
    if (!it.appstreamId.isEmpty()) {
        QString id = it.appstreamId.toLower();
        if (id.endsWith(QLatin1String(".desktop"))) {
            id.chop(8);
        }
        return id;
    }
    return QStringLiteral("name:") + normalisedName(it.name);
}
} // namespace

QList<AppEntity> buildAppEntities(const QList<Item> &items)
{
    // Union by AppStream ID, then merge groups that share a normalised name (Flatpak "VLC" vs pacman "vlc").
    QHash<QString, int> byKey;
    QList<AppEntity> entities;
    QHash<QString, int> byName;
    for (const Item &it : items) {
        if (it.kind != Kind::Application) {
            continue;
        }
        const QString key = appKey(it);
        const QString nameKey = normalisedName(it.name);
        int idx = byKey.value(key, -1);
        if (idx < 0) {
            idx = byName.value(nameKey, -1);
        }
        if (idx < 0) {
            idx = int(entities.size());
            entities.append({key, {}});
        }
        byKey.insert(key, idx);
        byName.insert(nameKey, idx);
        entities[idx].members.append(it.ref);
    }
    return entities;
}

QList<AppEntity> crossSourceDuplicates(const QList<Item> &items)
{
    QHash<ItemRef, Source> sourceOf;
    QList<Item> considered; // games are not packages of the same app, whatever their name
    for (const Item &i : items) {
        if (i.ref.source != Source::Game && i.ref.source != Source::Container && i.ref.source != Source::Unmanaged) {
            considered.append(i);
        }
    }
    for (const Item &i : considered) {
        sourceOf.insert(i.ref, i.ref.source == Source::Aur ? Source::Native : i.ref.source);
    }
    QList<AppEntity> out;
    for (const AppEntity &e : buildAppEntities(considered)) {
        QSet<Source> sources;
        for (const ItemRef &m : e.members) {
            sources.insert(sourceOf.value(m));
        }
        if (sources.size() > 1) {
            out.append(e);
        }
    }
    return out;
}
} // namespace Wrangler

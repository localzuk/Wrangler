// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/RunnerSearch.h"

#include "catalog/CatalogIndex.h"
#include "catalog/Matcher.h"
#include "model/Types.h"

#include <QFileInfo>
#include <QSet>

namespace Wrangler
{
QList<RunnerHit> runnerSearch(const QString &indexPath, const QString &query, int maxHits)
{
    const QString q = query.trimmed();
    if (q.size() < 3 || !QFileInfo::exists(indexPath)) {
        return {};
    }
    const CatalogIndex index(indexPath);
    // AUR and Snap results need the network or an opt-in; the runner only offers what is already indexed.
    const quint32 mask = (1u << int(Source::Native)) | (1u << int(Source::Flatpak)) | (1u << int(Source::AppImage));
    const QList<CatalogApp> apps = Matcher().group(index.search(q, 100, mask));

    QList<RunnerHit> out;
    for (const CatalogApp &app : apps) {
        if (out.size() >= maxHits) {
            break;
        }
        QStringList sources;
        QSet<int> seen;
        for (const CatalogEntry &m : app.members) {
            if (!seen.contains(int(m.ref.source))) {
                seen.insert(int(m.ref.source));
                sources << sourceName(m.ref.source);
            }
        }
        RunnerHit h;
        h.key = app.key;
        h.title = app.name;
        h.subtitle = sources.join(QStringLiteral(", ")) +
                     (app.summary.isEmpty() ? QString() : QStringLiteral(" · ") + app.summary);
        h.icon = app.icon.isEmpty() ? QStringLiteral("system-software-install") : app.icon;
        const bool exact = app.name.compare(q, Qt::CaseInsensitive) == 0;
        const bool prefix = app.name.startsWith(q, Qt::CaseInsensitive);
        h.relevance = exact ? 0.9 : prefix ? 0.7 : 0.4;
        out.append(h);
    }
    return out;
}

QString runnerPageArgument(const RunnerHit &hit)
{
    return QStringLiteral("choose:") + QString(hit.title).remove(QLatin1Char(':'));
}
} // namespace Wrangler

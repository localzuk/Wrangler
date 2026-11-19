// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/SnapCatalog.h"

#include "backends/snap/SnapBackend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

namespace Wrangler
{
QList<CatalogEntry> parseSnapFind(const QByteArray &json)
{
    QList<CatalogEntry> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).object().value(QLatin1String("result")).toArray()) {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QLatin1String("name")).toString();
        if (name.isEmpty()) {
            continue;
        }
        CatalogEntry e;
        e.ref = {Source::Snap, name};
        const QString title = o.value(QLatin1String("title")).toString();
        e.name = title.isEmpty() ? name : title;
        e.summary = o.value(QLatin1String("summary")).toString();
        e.version = o.value(QLatin1String("version")).toString();
        e.publisher = o.value(QLatin1String("publisher")).toObject().value(QLatin1String("display-name")).toString();
        e.confinement = o.value(QLatin1String("confinement")).toString();
        e.base = o.value(QLatin1String("base")).toString();
        e.downloadSize = o.value(QLatin1String("download-size")).toVariant().toLongLong();
        e.installedSize = o.value(QLatin1String("installed-size")).toVariant().toLongLong();
        e.origin = o.value(QLatin1String("channel")).toString();
        if (e.origin.isEmpty()) {
            e.origin = QStringLiteral("latest/stable");
        }
        e.url = o.value(QLatin1String("store-url")).toString();
        e.license = o.value(QLatin1String("license")).toString();
        const QJsonArray ids = o.value(QLatin1String("common-ids")).toArray();
        if (!ids.isEmpty()) {
            e.appstreamId = ids.first().toString();
        }
        for (const QJsonValue &c : o.value(QLatin1String("categories")).toArray()) {
            e.categories << c.toObject().value(QLatin1String("name")).toString();
        }
        e.keywords = o.value(QLatin1String("description")).toString().left(300);
        e.hasAppData = !ids.isEmpty();
        out.append(e);
    }
    return out;
}

QList<CatalogEntry> snapFind(const QString &socketPath, const QString &query)
{
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), query);
    return parseSnapFind(
        SnapBackend::httpGet(socketPath, QStringLiteral("/v2/find?") + q.toString(QUrl::FullyEncoded)));
}
} // namespace Wrangler

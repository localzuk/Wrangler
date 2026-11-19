// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/HubFeed.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace Wrangler
{
QString hubIconUrl(const QString &relativePath)
{
    if (relativePath.isEmpty() || relativePath.startsWith(QLatin1Char('/')) ||
        relativePath.contains(QLatin1String("..")) || relativePath.contains(QLatin1Char('\\')) ||
        relativePath.contains(QLatin1Char(':')) ||
        !(relativePath.endsWith(QLatin1String(".png"), Qt::CaseInsensitive) ||
          relativePath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))) {
        return {};
    }
    QStringList parts;
    for (const QString &seg : relativePath.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        parts << QString::fromLatin1(QUrl::toPercentEncoding(seg));
    }
    return QStringLiteral("https://appimage.github.io/database/") + parts.join(QLatin1Char('/'));
}

QList<CatalogEntry> parseHubFeed(const QByteArray &json)
{
    QList<CatalogEntry> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).object().value(QLatin1String("items")).toArray()) {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QLatin1String("name")).toString();
        if (name.isEmpty()) {
            continue;
        }
        CatalogEntry e;
        e.ref = {Source::AppImage, name};
        e.name = name;
        e.summary = o.value(QLatin1String("description")).toString();
        e.origin = QStringLiteral("AppImageHub (unverified)");
        for (const QJsonValue &c : o.value(QLatin1String("categories")).toArray()) {
            e.categories << c.toString();
        }
        // The icon is not downloaded here: the entry only records where AppImageHub keeps it, and the UI loads it
        // when the card is on screen. Only plain relative paths are accepted, never anything that could leave the host.
        for (const QJsonValue &i : o.value(QLatin1String("icons")).toArray()) {
            const QString icon = hubIconUrl(i.toString());
            if (!icon.isEmpty()) {
                e.icon = icon;
                break;
            }
        }
        e.license = o.value(QLatin1String("license")).toString();
        const QJsonArray authors = o.value(QLatin1String("authors")).toArray();
        if (!authors.isEmpty()) {
            e.publisher = authors.first().toObject().value(QLatin1String("name")).toString();
        }
        // The GitHub repository ("owner/repo") is what Wrangler can download from; other links are kept for reference.
        for (const QJsonValue &l : o.value(QLatin1String("links")).toArray()) {
            const QJsonObject lo = l.toObject();
            const QString type = lo.value(QLatin1String("type")).toString();
            if (type == QLatin1String("GitHub")) {
                e.url = lo.value(QLatin1String("url")).toString();
                break;
            }
            if (type == QLatin1String("Download") && e.url.isEmpty()) {
                e.url = lo.value(QLatin1String("url")).toString();
            }
        }
        out.append(e);
    }
    return out;
}

bool saveHubCache(const QString &file, const QList<CatalogEntry> &entries)
{
    QJsonArray arr;
    for (const CatalogEntry &e : entries) {
        arr.append(QJsonObject{{QStringLiteral("name"), e.name},
                               {QStringLiteral("summary"), e.summary},
                               {QStringLiteral("publisher"), e.publisher},
                               {QStringLiteral("url"), e.url},
                               {QStringLiteral("icon"), e.icon},
                               {QStringLiteral("license"), e.license},
                               {QStringLiteral("categories"), QJsonArray::fromStringList(e.categories)}});
    }
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact)) > 0;
}

QList<CatalogEntry> loadHubCache(const QString &file)
{
    QList<CatalogEntry> out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        return out;
    }
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        CatalogEntry e;
        e.name = o.value(QLatin1String("name")).toString();
        e.ref = {Source::AppImage, e.name};
        e.summary = o.value(QLatin1String("summary")).toString();
        e.publisher = o.value(QLatin1String("publisher")).toString();
        e.url = o.value(QLatin1String("url")).toString();
        e.icon = o.value(QLatin1String("icon")).toString();
        if (!e.icon.startsWith(QLatin1String("https://appimage.github.io/database/"))) {
            e.icon.clear(); // the cache is a file on disk: only our own host's icons are trusted from it
        }
        e.license = o.value(QLatin1String("license")).toString();
        e.origin = QStringLiteral("AppImageHub (unverified)");
        for (const QJsonValue &c : o.value(QLatin1String("categories")).toArray()) {
            e.categories << c.toString();
        }
        out.append(e);
    }
    return out;
}
} // namespace Wrangler

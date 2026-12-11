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
        // Newer snapd lists links by kind; older ones give only a website.
        const QJsonArray websites =
            o.value(QLatin1String("links")).toObject().value(QLatin1String("website")).toArray();
        e.homepage = websites.isEmpty() ? o.value(QLatin1String("website")).toString() : websites.first().toString();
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

namespace
{
bool webAddress(const QString &url)
{
    return url.startsWith(QLatin1String("https://")) || url.startsWith(QLatin1String("http://"));
}

// A snap's description is plain text: blank lines between paragraphs, "* " or "- " for list items. As AppStream
// markup (escaped), so the same converter turns it into rich text.
QString plainTextToMarkup(const QString &text)
{
    QString out;
    QStringList para;
    QStringList items;
    const auto flushPara = [&] {
        if (!para.isEmpty()) {
            out += QStringLiteral("<p>") + para.join(QLatin1Char(' ')).toHtmlEscaped() + QStringLiteral("</p>");
            para.clear();
        }
    };
    const auto flushItems = [&] {
        if (!items.isEmpty()) {
            out += QStringLiteral("<ul>");
            for (const QString &i : std::as_const(items)) {
                out += QStringLiteral("<li>") + i.toHtmlEscaped() + QStringLiteral("</li>");
            }
            out += QStringLiteral("</ul>");
            items.clear();
        }
    };
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) {
            flushPara();
            flushItems();
        } else if (line.startsWith(QLatin1String("* ")) || line.startsWith(QLatin1String("- ")) ||
                   line.startsWith(QStringLiteral("\u2022 "))) {
            flushPara();
            items << line.mid(2).trimmed();
        } else if (!items.isEmpty() && raw.startsWith(QLatin1Char(' '))) {
            items.last() += QLatin1Char(' ') + line; // a list item wrapped onto the next line
        } else {
            flushItems();
            para << line;
        }
    }
    flushPara();
    flushItems();
    return out;
}
} // namespace

AppDetails parseSnapDetails(const QByteArray &json)
{
    AppDetails out;
    const QJsonArray result = QJsonDocument::fromJson(json).object().value(QLatin1String("result")).toArray();
    if (result.isEmpty()) {
        return out;
    }
    const QJsonObject o = result.first().toObject();
    out.description = plainTextToMarkup(o.value(QLatin1String("description")).toString());
    out.developer = o.value(QLatin1String("publisher")).toObject().value(QLatin1String("display-name")).toString();
    for (const QJsonValue &m : o.value(QLatin1String("media")).toArray()) {
        const QJsonObject mo = m.toObject();
        const QString url = mo.value(QLatin1String("url")).toString();
        if (mo.value(QLatin1String("type")).toString() == QLatin1String("screenshot") && webAddress(url)) {
            out.screenshots.append({url, url, QString()});
        }
    }
    // Newer snapd lists links by kind; older ones give only a website and a contact.
    const auto addLink = [&out](const QString &kind, const QString &url) {
        if (!webAddress(url)) {
            return;
        }
        for (const AppLink &l : std::as_const(out.links)) {
            if (l.kind == kind) {
                return;
            }
        }
        out.links.append({kind, url});
    };
    static const QList<std::pair<QLatin1String, QString>> kinds{
        {QLatin1String("website"), QStringLiteral("homepage")},
        {QLatin1String("issues"), QStringLiteral("bugtracker")},
        {QLatin1String("source"), QStringLiteral("vcs-browser")},
        {QLatin1String("donations"), QStringLiteral("donation")},
        {QLatin1String("contact"), QStringLiteral("contact")}};
    const QJsonObject links = o.value(QLatin1String("links")).toObject();
    for (const auto &[snapKind, kind] : kinds) {
        for (const QJsonValue &u : links.value(snapKind).toArray()) {
            addLink(kind, u.toString());
        }
    }
    addLink(QStringLiteral("homepage"), o.value(QLatin1String("website")).toString());
    addLink(QStringLiteral("contact"), o.value(QLatin1String("contact")).toString());
    return out;
}

AppDetails snapDetails(const QString &socketPath, const QString &snapName)
{
    if (snapName.isEmpty()) {
        return {};
    }
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("name"), snapName);
    return parseSnapDetails(
        SnapBackend::httpGet(socketPath, QStringLiteral("/v2/find?") + q.toString(QUrl::FullyEncoded)));
}

AppDetails installedSnapDetails(const QString &socketPath, const QString &snapName)
{
    if (snapName.isEmpty()) {
        return {};
    }
    // One snap object rather than a list of them: wrapped so the store answer's parser reads it.
    const QJsonObject result =
        QJsonDocument::fromJson(
            SnapBackend::httpGet(socketPath,
                                 QStringLiteral("/v2/snaps/") + QString::fromUtf8(QUrl::toPercentEncoding(snapName))))
            .object()
            .value(QLatin1String("result"))
            .toObject();
    if (result.isEmpty()) {
        return {};
    }
    return parseSnapDetails(
        QJsonDocument(QJsonObject{{QStringLiteral("result"), QJsonArray{result}}}).toJson(QJsonDocument::Compact));
}

QList<CatalogEntry> snapFind(const QString &socketPath, const QString &query)
{
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), query);
    return parseSnapFind(
        SnapBackend::httpGet(socketPath, QStringLiteral("/v2/find?") + q.toString(QUrl::FullyEncoded)));
}
} // namespace Wrangler

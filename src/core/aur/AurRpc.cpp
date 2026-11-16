// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "aur/AurRpc.h"

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace Wrangler
{
namespace
{
QDateTime fromEpoch(const QJsonValue &v)
{
    const qint64 t = v.toVariant().toLongLong();
    return t > 0 ? QDateTime::fromSecsSinceEpoch(t) : QDateTime();
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &i : v.toArray()) {
        out << i.toString();
    }
    return out;
}

bool allowed(const QUrl &u)
{
    return u.scheme() == QLatin1String("https") ||
           (u.scheme() == QLatin1String("http") &&
            (u.host() == QLatin1String("127.0.0.1") || u.host() == QLatin1String("localhost")));
}

// QUrlQuery leaves '+' as it is, and the AUR (like any form decoder) reads a bare '+' as a space, so names like
// "libc++" or "gtk+" would be looked up as "libc  ". Spell it out.
QString queryValue(QString v)
{
    v.replace(QLatin1Char('%'), QLatin1String("%25"));
    v.replace(QLatin1Char('+'), QLatin1String("%2B"));
    v.replace(QLatin1Char('&'), QLatin1String("%26"));
    v.replace(QLatin1Char('='), QLatin1String("%3D"));
    v.replace(QLatin1Char('#'), QLatin1String("%23"));
    return v;
}

QByteArray get(const QUrl &url, QString *error)
{
    if (!allowed(url)) {
        if (error) {
            *error = QObject::tr("Refusing to contact %1").arg(url.toString());
        }
        return {};
    }
    QNetworkAccessManager net;
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = net.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    loop.exec();
    QByteArray body;
    if (!reply->isFinished()) {
        reply->abort();
        if (error) {
            *error = QObject::tr("The AUR did not answer in time");
        }
    } else if (reply->error() != QNetworkReply::NoError) {
        if (error) {
            *error = QObject::tr("Could not reach the AUR: %1").arg(reply->errorString());
        }
    } else {
        body = reply->readAll();
    }
    delete reply;
    return body;
}
} // namespace

QList<AurPackage> parseAurRpc(const QByteArray &json, QString *error)
{
    QList<AurPackage> out;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value(QLatin1String("type")).toString() == QLatin1String("error")) {
        if (error) {
            *error = root.value(QLatin1String("error")).toString();
        }
        return out;
    }
    for (const QJsonValue &v : root.value(QLatin1String("results")).toArray()) {
        const QJsonObject o = v.toObject();
        AurPackage p;
        p.name = o.value(QLatin1String("Name")).toString();
        if (p.name.isEmpty()) {
            continue;
        }
        p.packageBase = o.value(QLatin1String("PackageBase")).toString();
        p.version = o.value(QLatin1String("Version")).toString();
        p.description = o.value(QLatin1String("Description")).toString();
        p.maintainer = o.value(QLatin1String("Maintainer")).toString();
        p.url = o.value(QLatin1String("URL")).toString();
        p.votes = o.value(QLatin1String("NumVotes")).toInt();
        p.popularity = o.value(QLatin1String("Popularity")).toDouble();
        p.firstSubmitted = fromEpoch(o.value(QLatin1String("FirstSubmitted")));
        p.lastModified = fromEpoch(o.value(QLatin1String("LastModified")));
        p.outOfDate = fromEpoch(o.value(QLatin1String("OutOfDate")));
        p.depends = strings(o.value(QLatin1String("Depends")));
        p.makeDepends = strings(o.value(QLatin1String("MakeDepends")));
        p.checkDepends = strings(o.value(QLatin1String("CheckDepends")));
        p.optDepends = strings(o.value(QLatin1String("OptDepends")));
        out.append(p);
    }
    return out;
}

QList<AurPackage> aurSearchBlocking(const QString &text, QString *error, const QString &base)
{
    QUrl url(base + QStringLiteral("/rpc/v5/search/") + QString::fromLatin1(QUrl::toPercentEncoding(text.trimmed())));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("by"), QStringLiteral("name-desc"));
    url.setQuery(q);
    const QByteArray body = get(url, error);
    QList<AurPackage> all = parseAurRpc(body, error);
    // Most popular first; the AUR returns everything that matches, which can be thousands.
    std::stable_sort(all.begin(), all.end(),
                     [](const AurPackage &a, const AurPackage &b) { return a.popularity > b.popularity; });
    return all.mid(0, 50);
}

QList<AurPackage> aurInfoBlocking(const QStringList &names, QString *error, const QString &base)
{
    QList<AurPackage> out;
    for (qsizetype i = 0; i < names.size(); i += 150) {
        QUrl url(base + QStringLiteral("/rpc/v5/info"));
        QUrlQuery q;
        for (const QString &n : names.mid(i, 150)) {
            q.addQueryItem(QStringLiteral("arg[]"), queryValue(n));
        }
        url.setQuery(q);
        out += parseAurRpc(get(url, error), error);
    }
    return out;
}

QByteArray aurFetchFileBlocking(const QString &packageBase, const QString &file, QString *error, const QString &base)
{
    QUrl url(base + QStringLiteral("/cgit/aur.git/plain/") + QString::fromLatin1(QUrl::toPercentEncoding(file, "/")));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("h"), queryValue(packageBase));
    url.setQuery(q);
    return get(url, error);
}
} // namespace Wrangler

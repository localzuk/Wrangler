// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "updates/NewsFeed.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <memory>

namespace Wrangler
{
namespace
{
QDateTime parseDate(const QString &text)
{
    const QString t = text.trimmed();
    QDateTime d = QDateTime::fromString(t, Qt::RFC2822Date);
    if (!d.isValid()) {
        // Feeds sometimes get the weekday wrong; the date itself is what matters.
        static const QRegularExpression weekday(QStringLiteral("^[A-Za-z]{3},\\s*"));
        d = QDateTime::fromString(QString(t).remove(weekday), Qt::RFC2822Date);
    }
    if (!d.isValid()) {
        d = QDateTime::fromString(t, Qt::ISODate);
    }
    return d;
}

QString plain(QString html)
{
    html.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    return html.simplified().left(600);
}
} // namespace

bool looksLikeManualIntervention(const QString &title, const QString &summary)
{
    static const QRegularExpression re(
        QStringLiteral("manual intervention|requires? (manual|user) (intervention|action)|action required|before "
                       "(upgrading|updating)|breaking change"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(title).hasMatch() || re.match(summary).hasMatch();
}

QList<NewsItem> parseNewsFeed(const QByteArray &xml, const QString &source)
{
    QList<NewsItem> out;
    QXmlStreamReader r(xml);
    NewsItem cur;
    bool inItem = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const QString n = r.name().toString();
            if (n == QLatin1String("item") || n == QLatin1String("entry")) {
                inItem = true;
                cur = NewsItem();
                cur.source = source;
            } else if (inItem) {
                if (n == QLatin1String("title")) {
                    cur.title = r.readElementText().simplified();
                } else if (n == QLatin1String("link")) {
                    const QString href = r.attributes().value(QLatin1String("href")).toString(); // Atom
                    const QString text = r.readElementText().trimmed();                          // RSS
                    cur.link = text.isEmpty() ? href : text;
                } else if (n == QLatin1String("pubDate") || n == QLatin1String("published") ||
                           n == QLatin1String("updated")) {
                    const QDateTime d = parseDate(r.readElementText());
                    if (!cur.date.isValid()) {
                        cur.date = d;
                    }
                } else if (n == QLatin1String("description") || n == QLatin1String("summary") ||
                           n == QLatin1String("content")) {
                    if (cur.summary.isEmpty()) {
                        cur.summary = plain(r.readElementText());
                    }
                }
            }
        } else if (r.isEndElement() && inItem &&
                   (r.name() == QLatin1String("item") || r.name() == QLatin1String("entry"))) {
            inItem = false;
            if (!cur.title.isEmpty()) {
                cur.manualIntervention = looksLikeManualIntervention(cur.title, cur.summary);
                out.append(cur);
            }
        }
    }
    return out;
}

NewsClient::NewsClient(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<QList<Wrangler::NewsItem>>();
}

QList<NewsClient::Feed> NewsClient::defaultFeeds()
{
    return {{QStringLiteral("Arch Linux"), QStringLiteral("https://archlinux.org/feeds/news/")},
            {QStringLiteral("CachyOS"), QStringLiteral("https://cachyos.org/rss.xml")}};
}

void NewsClient::fetch(const QList<Feed> &feeds)
{
    struct State {
        QList<NewsItem> items;
        QStringList errors;
        int pending = 0;
    };
    auto st = std::make_shared<State>();
    st->pending = int(feeds.size());
    if (feeds.isEmpty()) {
        Q_EMIT fetched({}, {});
        return;
    }
    for (const Feed &f : feeds) {
        const QUrl url(f.url);
        const bool ok = url.scheme() == QLatin1String("https") ||
                        (url.scheme() == QLatin1String("http") &&
                         (url.host() == QLatin1String("127.0.0.1") || url.host() == QLatin1String("localhost")));
        auto done = [this, st] {
            if (--st->pending == 0) {
                std::stable_sort(st->items.begin(), st->items.end(),
                                 [](const NewsItem &a, const NewsItem &b) { return a.date > b.date; });
                Q_EMIT fetched(st->items, st->errors);
            }
        };
        if (!ok) {
            st->errors << tr("%1: refusing to contact %2").arg(f.name, f.url);
            done();
            continue;
        }
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [reply, f, st, done] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                st->errors << QObject::tr("%1: %2").arg(f.name, reply->errorString());
            } else {
                const QList<NewsItem> items = parseNewsFeed(reply->readAll(), f.name);
                if (items.isEmpty()) {
                    st->errors << QObject::tr("%1: the feed could not be read").arg(f.name);
                }
                st->items += items;
            }
            done();
        });
    }
}
} // namespace Wrangler

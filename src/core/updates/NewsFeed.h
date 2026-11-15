// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>

namespace Wrangler
{
struct NewsItem {
    QString source; // "Arch Linux", "CachyOS"
    QString title;
    QString link;
    QString summary;
    QDateTime date;
    bool manualIntervention = false; // the post says an update needs the user to do something by hand
};

// RSS 2.0 and Atom, the two shapes the Arch and CachyOS feeds come in.
QList<NewsItem> parseNewsFeed(const QByteArray &xml, const QString &source);
bool looksLikeManualIntervention(const QString &title, const QString &summary);

// Fetches the distribution news feeds. Network only when asked; https only.
class NewsClient : public QObject
{
    Q_OBJECT
  public:
    struct Feed {
        QString name;
        QString url;
    };
    explicit NewsClient(QObject *parent = nullptr);
    static QList<Feed> defaultFeeds();

    void fetch(const QList<Feed> &feeds);

  Q_SIGNALS:
    // Newest first. `errors` names feeds that could not be read; the rest still arrive.
    void fetched(const QList<Wrangler::NewsItem> &items, const QStringList &errors);

  private:
    QNetworkAccessManager m_net;
};
} // namespace Wrangler
Q_DECLARE_METATYPE(QList<Wrangler::NewsItem>)

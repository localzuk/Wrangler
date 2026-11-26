// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>

class QNetworkAccessManager;

namespace Wrangler
{
// A store answer as plain text: tags removed and HTML entities decoded.
QString steamPlainText(const QString &html);
// The short description in the store's appdetails answer for `appid`. `answered` is false when this is not an answer
// at all (rate limit page, damaged reply); an answer with nothing to say gives an empty string.
QString parseSteamAppDetails(const QByteArray &json, const QString &appid, bool *answered);

// Short game descriptions from the Steam store, asked for one at a time, only for games the user is looking at, and
// remembered in a file so each is asked once. The store allows only so many requests in a few minutes, so they are
// spaced out, and a refusal pauses everything for a while.
class SteamDescriptions : public QObject
{
    Q_OBJECT
  public:
    explicit SteamDescriptions(const QString &cacheFile, QObject *parent = nullptr);

    void setBase(const QString &base) { m_base = base; }
    void setCacheFile(const QString &file);
    void setTiming(int betweenMs, int pauseMs)
    {
        m_betweenMs = betweenMs;
        m_pauseMs = pauseMs;
    }
    // What is remembered; empty if nothing is (or the store had nothing).
    QString text(const QString &appid) const { return m_cache.value(appid).text; }
    // Asks the store unless the answer is already here. The newest wish is served first.
    void want(const QString &appid);
    // Forgets what is waiting to be asked (the setting was switched off).
    void clearQueue() { m_queue.clear(); }

  Q_SIGNALS:
    void ready(const QString &appid, const QString &text);

  private:
    struct Entry {
        QString text;
        QDateTime fetched;
    };
    void load();
    void save() const;
    void next();

    QString m_file;
    QString m_base = QStringLiteral("https://store.steampowered.com");
    QHash<QString, Entry> m_cache;
    QStringList m_queue;
    QString m_asking;
    QNetworkAccessManager *m_net = nullptr;
    QTimer m_timer;
    int m_betweenMs = 1600; // under 200 requests in five minutes
    int m_pauseMs = 5 * 60 * 1000;
};
} // namespace Wrangler

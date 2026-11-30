// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <optional>

class QNetworkAccessManager;

namespace Wrangler
{
class Preferences;

// What ProtonDB's players report about running a Windows game on Linux through Proton.
struct ProtonRating {
    bool reported = false; // false: ProtonDB has no reports for this game
    QString tier;          // platinum, gold, silver, bronze, borked or pending
    QString trendingTier;  // the tier of recent reports
    QString bestReportedTier;
    QString confidence; // ProtonDB's own word: "strong", "good", "moderate", "low"...
    int total = 0;      // how many reports
    double score = 0;
    QDateTime fetched;
};
// ProtonDB's summary answer (https://www.protondb.com/api/v1/reports/summaries/<appid>.json). Nothing when it is not
// one (a damaged reply, an error page).
std::optional<ProtonRating> parseProtonDbSummary(const QByteArray &json);
// The game's page on ProtonDB, for people to read the reports themselves.
QString protonDbPage(const QString &appid);
// "Platinum", "Gold"... in the user's language; "Native" for "native".
QString protonTierLabel(const QString &tier);

// ProtonDB ratings for Windows games, asked for one at a time, only for games on screen, remembered for a week in a
// file. Nothing is asked while the setting is off. Each request names one Steam app id; no cookies are sent.
class ProtonDb : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY enabledChanged)
  public:
    ProtonDb(const QString &cacheFile, Preferences *prefs, QObject *parent = nullptr);

    void setBase(const QString &base) { m_base = base; }
    void setTiming(int betweenMs, int pauseMs)
    {
        m_betweenMs = betweenMs;
        m_pauseMs = pauseMs;
    }
    void setMaxAge(qint64 seconds) { m_maxAge = seconds; }
    // Answers without the network (the fake backend); nothing from it is saved.
    using Responder = std::function<std::optional<ProtonRating>(const QString &appid)>;
    void setResponder(Responder r) { m_responder = std::move(r); }

    bool enabled() const;
    // {known, reported, tier, label, trendingTier, trendingLabel, total, confidence, url}. `known` is false until an
    // answer is here (want() asks for one).
    Q_INVOKABLE QVariantMap rating(const QString &appid) const;
    // Asks ProtonDB unless a fresh answer is already here, the setting is off, or `appid` is not a Steam app id. The
    // newest wish is served first.
    Q_INVOKABLE void want(const QString &appid);
    Q_INVOKABLE QString pageUrl(const QString &appid) const { return protonDbPage(appid); }

  Q_SIGNALS:
    void ratingReady(const QString &appid);
    void enabledChanged();

  private:
    void load();
    void save() const;
    void next();
    void store(const QString &appid, const ProtonRating &r);

    QString m_file;
    Preferences *m_prefs;
    QString m_base = QStringLiteral("https://www.protondb.com");
    QHash<QString, ProtonRating> m_cache;
    QStringList m_queue;
    QString m_asking;
    QNetworkAccessManager *m_net = nullptr;
    QTimer m_timer;
    Responder m_responder;
    int m_betweenMs = 400;
    int m_pauseMs = 5 * 60 * 1000;
    qint64 m_maxAge = 7 * 24 * 3600;
    bool m_wasEnabled = true;
};
} // namespace Wrangler

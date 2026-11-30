// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "games/ProtonDb.h"

#include "model/Preferences.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>

namespace Wrangler
{
namespace
{
constexpr int MaxWaiting = 60;

bool steamAppId(const QString &appid)
{
    static const QRegularExpression re(QStringLiteral("^[1-9][0-9]{0,9}$"));
    return re.match(appid).hasMatch();
}

bool knownTier(const QString &tier)
{
    static const QStringList tiers{QStringLiteral("platinum"), QStringLiteral("gold"),   QStringLiteral("silver"),
                                   QStringLiteral("bronze"),   QStringLiteral("borked"), QStringLiteral("pending")};
    return tiers.contains(tier);
}
} // namespace

std::optional<ProtonRating> parseProtonDbSummary(const QByteArray &json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QString tier = o.value(QStringLiteral("tier")).toString().toLower();
    if (!knownTier(tier)) {
        return std::nullopt;
    }
    ProtonRating r;
    r.reported = true;
    r.tier = tier;
    const QString trending = o.value(QStringLiteral("trendingTier")).toString().toLower();
    r.trendingTier = knownTier(trending) ? trending : QString();
    const QString best = o.value(QStringLiteral("bestReportedTier")).toString().toLower();
    r.bestReportedTier = knownTier(best) ? best : QString();
    r.confidence = o.value(QStringLiteral("confidence")).toString().left(20);
    r.total = qMax(0, o.value(QStringLiteral("total")).toInt());
    r.score = o.value(QStringLiteral("score")).toDouble();
    return r;
}

QString protonDbPage(const QString &appid)
{
    return steamAppId(appid) ? QStringLiteral("https://www.protondb.com/app/") + appid : QString();
}

QString protonTierLabel(const QString &tier)
{
    static const QHash<QString, const char *> labels = {
        {QStringLiteral("platinum"), QT_TRANSLATE_NOOP("ProtonDb", "Platinum")},
        {QStringLiteral("gold"), QT_TRANSLATE_NOOP("ProtonDb", "Gold")},
        {QStringLiteral("silver"), QT_TRANSLATE_NOOP("ProtonDb", "Silver")},
        {QStringLiteral("bronze"), QT_TRANSLATE_NOOP("ProtonDb", "Bronze")},
        {QStringLiteral("borked"), QT_TRANSLATE_NOOP("ProtonDb", "Borked")},
        {QStringLiteral("pending"), QT_TRANSLATE_NOOP("ProtonDb", "Pending")},
        {QStringLiteral("native"), QT_TRANSLATE_NOOP("ProtonDb", "Native")},
    };
    const auto it = labels.constFind(tier);
    return it == labels.constEnd() ? QString() : QCoreApplication::translate("ProtonDb", it.value());
}

ProtonDb::ProtonDb(const QString &cacheFile, Preferences *prefs, QObject *parent)
    : QObject(parent), m_file(cacheFile), m_prefs(prefs)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &ProtonDb::next);
    load();
    if (m_prefs) {
        m_wasEnabled = m_prefs->protonDb();
        connect(m_prefs, &Preferences::changed, this, [this] {
            if (m_wasEnabled == m_prefs->protonDb()) {
                return;
            }
            m_wasEnabled = m_prefs->protonDb();
            if (!m_wasEnabled) {
                m_queue.clear(); // switched off: what was waiting is not asked
            }
            Q_EMIT enabledChanged();
        });
    }
}

bool ProtonDb::enabled() const
{
    return !m_prefs || m_prefs->protonDb();
}

void ProtonDb::load()
{
    QFile f(m_file);
    if (m_file.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        if (!steamAppId(it.key())) {
            continue;
        }
        ProtonRating r;
        r.reported = o.value(QStringLiteral("reported")).toBool();
        r.tier = o.value(QStringLiteral("tier")).toString();
        if (r.reported && !knownTier(r.tier)) {
            continue;
        }
        r.trendingTier = o.value(QStringLiteral("trending")).toString();
        r.bestReportedTier = o.value(QStringLiteral("best")).toString();
        r.confidence = o.value(QStringLiteral("confidence")).toString();
        r.total = o.value(QStringLiteral("total")).toInt();
        r.score = o.value(QStringLiteral("score")).toDouble();
        r.fetched = QDateTime::fromSecsSinceEpoch(o.value(QStringLiteral("fetched")).toInteger());
        m_cache.insert(it.key(), r);
    }
}

void ProtonDb::save() const
{
    if (m_file.isEmpty()) {
        return;
    }
    QJsonObject all;
    for (auto it = m_cache.cbegin(); it != m_cache.cend(); ++it) {
        all.insert(it.key(), QJsonObject{{QStringLiteral("reported"), it->reported},
                                         {QStringLiteral("tier"), it->tier},
                                         {QStringLiteral("trending"), it->trendingTier},
                                         {QStringLiteral("best"), it->bestReportedTier},
                                         {QStringLiteral("confidence"), it->confidence},
                                         {QStringLiteral("total"), it->total},
                                         {QStringLiteral("score"), it->score},
                                         {QStringLiteral("fetched"), it->fetched.toSecsSinceEpoch()}});
    }
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QVariantMap ProtonDb::rating(const QString &appid) const
{
    const auto it = m_cache.constFind(appid);
    if (it == m_cache.constEnd()) {
        return {{QStringLiteral("known"), false}, {QStringLiteral("url"), protonDbPage(appid)}};
    }
    return {{QStringLiteral("known"), true},
            {QStringLiteral("reported"), it->reported},
            {QStringLiteral("tier"), it->tier},
            {QStringLiteral("label"), protonTierLabel(it->tier)},
            {QStringLiteral("trendingTier"), it->trendingTier},
            {QStringLiteral("trendingLabel"), protonTierLabel(it->trendingTier)},
            {QStringLiteral("total"), it->total},
            {QStringLiteral("confidence"), it->confidence},
            {QStringLiteral("url"), protonDbPage(appid)}};
}

void ProtonDb::want(const QString &appid)
{
    if (!enabled() || !steamAppId(appid) || appid == m_asking) {
        return;
    }
    const auto have = m_cache.constFind(appid);
    if (have != m_cache.constEnd() && have->fetched.secsTo(QDateTime::currentDateTime()) < m_maxAge) {
        return; // fresh enough
    }
    if (m_responder) {
        if (const std::optional<ProtonRating> r = m_responder(appid)) {
            m_cache.insert(appid, *r);
            Q_EMIT ratingReady(appid);
        }
        return;
    }
    m_queue.removeAll(appid);
    m_queue.append(appid);
    while (m_queue.size() > MaxWaiting) {
        m_queue.removeFirst(); // scrolled past long ago
    }
    if (m_asking.isEmpty() && !m_timer.isActive()) {
        m_timer.start(0);
    }
}

void ProtonDb::store(const QString &appid, const ProtonRating &r)
{
    m_cache.insert(appid, r);
    save();
    Q_EMIT ratingReady(appid);
}

void ProtonDb::next()
{
    if (!m_asking.isEmpty() || m_queue.isEmpty() || !enabled()) {
        return;
    }
    m_asking = m_queue.takeLast();
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    QNetworkRequest req(QUrl(m_base + QStringLiteral("/api/v1/reports/summaries/%1.json").arg(m_asking)));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QString appid = std::exchange(m_asking, {});
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool answered = false;
        if (reply->error() == QNetworkReply::NoError) {
            if (std::optional<ProtonRating> r = parseProtonDbSummary(reply->read(64 * 1024))) {
                r->fetched = QDateTime::currentDateTime();
                store(appid, *r);
                answered = true;
            }
        } else if (status == 404) {
            // No reports yet: remembered too, so it is not asked again for a week.
            ProtonRating none;
            none.fetched = QDateTime::currentDateTime();
            store(appid, none);
            answered = true;
        }
        if (!answered) {
            m_queue.append(appid); // refused or unreachable: wait, then try again
        }
        if (!m_queue.isEmpty()) {
            m_timer.start(answered ? m_betweenMs : m_pauseMs);
        }
    });
}
} // namespace Wrangler

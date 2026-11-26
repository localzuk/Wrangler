// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/SteamDescriptions.h"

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
constexpr qint64 EmptyLasts = 30 * 24 * 3600; // a game with nothing to say is asked again after a month
constexpr int MaxLength = 600;
} // namespace

QString steamPlainText(const QString &html)
{
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression entity(QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z]{2,8});"));
    QString text = html;
    text.replace(tags, QStringLiteral(" "));
    static const QHash<QString, QString> named{
        {QStringLiteral("amp"), QStringLiteral("&")},   {QStringLiteral("lt"), QStringLiteral("<")},
        {QStringLiteral("gt"), QStringLiteral(">")},    {QStringLiteral("quot"), QStringLiteral("\"")},
        {QStringLiteral("apos"), QStringLiteral("'")},  {QStringLiteral("nbsp"), QStringLiteral(" ")},
        {QStringLiteral("trade"), QStringLiteral("™")}, {QStringLiteral("reg"), QStringLiteral("®")},
        {QStringLiteral("copy"), QStringLiteral("©")},  {QStringLiteral("ndash"), QStringLiteral("–")},
        {QStringLiteral("mdash"), QStringLiteral("—")}, {QStringLiteral("hellip"), QStringLiteral("…")},
        {QStringLiteral("rsquo"), QStringLiteral("’")}, {QStringLiteral("lsquo"), QStringLiteral("‘")},
        {QStringLiteral("rdquo"), QStringLiteral("”")}, {QStringLiteral("ldquo"), QStringLiteral("“")}};
    QString out;
    qsizetype from = 0;
    auto it = entity.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += text.mid(from, m.capturedStart() - from);
        from = m.capturedEnd();
        const QString name = m.captured(1);
        QString value = m.captured(0);
        if (name.startsWith(QLatin1Char('#'))) {
            const bool hex = name.size() > 1 && name.at(1).toLower() == QLatin1Char('x');
            bool ok = false;
            const char32_t c = name.mid(hex ? 2 : 1).toUInt(&ok, hex ? 16 : 10);
            if (ok && c > 0 && c <= 0x10FFFF) {
                value = QString::fromUcs4(&c, 1);
            }
        } else if (named.contains(name)) {
            value = named.value(name);
        }
        out += value;
    }
    out += text.mid(from);
    return out.simplified().left(MaxLength);
}

QString parseSteamAppDetails(const QByteArray &json, const QString &appid, bool *answered)
{
    const QJsonObject app = QJsonDocument::fromJson(json).object().value(appid).toObject();
    *answered = app.contains(QStringLiteral("success"));
    if (!app.value(QStringLiteral("success")).toBool()) {
        return {};
    }
    return steamPlainText(
        app.value(QStringLiteral("data")).toObject().value(QStringLiteral("short_description")).toString());
}

SteamDescriptions::SteamDescriptions(const QString &cacheFile, QObject *parent) : QObject(parent), m_file(cacheFile)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SteamDescriptions::next);
    load();
}

void SteamDescriptions::setCacheFile(const QString &file)
{
    m_file = file;
    m_cache.clear();
    load();
}

void SteamDescriptions::load()
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        m_cache.insert(it.key(), {o.value(QStringLiteral("text")).toString(),
                                  QDateTime::fromSecsSinceEpoch(o.value(QStringLiteral("fetched")).toInteger())});
    }
}

void SteamDescriptions::save() const
{
    QJsonObject all;
    for (auto it = m_cache.cbegin(); it != m_cache.cend(); ++it) {
        all.insert(it.key(), QJsonObject{{QStringLiteral("text"), it->text},
                                         {QStringLiteral("fetched"), it->fetched.toSecsSinceEpoch()}});
    }
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void SteamDescriptions::want(const QString &appid)
{
    bool numeric = false;
    appid.toUInt(&numeric);
    if (!numeric || appid == m_asking) {
        return;
    }
    const auto have = m_cache.constFind(appid);
    if (have != m_cache.constEnd() &&
        (!have->text.isEmpty() || have->fetched.secsTo(QDateTime::currentDateTime()) < EmptyLasts)) {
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

void SteamDescriptions::next()
{
    if (!m_asking.isEmpty() || m_queue.isEmpty()) {
        return;
    }
    m_asking = m_queue.takeLast();
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    QNetworkRequest req(
        QUrl(m_base + QStringLiteral("/api/appdetails?appids=%1&filters=basic&l=english").arg(m_asking)));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(20000);
    QNetworkReply *r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        const QString appid = std::exchange(m_asking, {});
        bool answered = false;
        const QString text =
            r->error() == QNetworkReply::NoError ? parseSteamAppDetails(r->readAll(), appid, &answered) : QString();
        if (answered) {
            m_cache.insert(appid, {text, QDateTime::currentDateTime()});
            save();
            if (!text.isEmpty()) {
                Q_EMIT ready(appid, text);
            }
        } else {
            m_queue.append(appid); // refused or unreachable: wait, then try again
        }
        if (!m_queue.isEmpty()) {
            m_timer.start(answered ? m_betweenMs : m_pauseMs);
        }
    });
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/Ratings.h"

#include "catalog/BrowseFilter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QVariantList>
#include <array>

namespace Wrangler
{
QString ratingKey(QString appId)
{
    appId = appId.trimmed().toLower();
    if (appId.endsWith(QLatin1String(".desktop"))) {
        appId.chop(8);
    }
    return appId;
}

QHash<QString, Rating> parseRatings(const QByteArray &json)
{
    // key -> star counts 0..5, summed over every spelling of the id
    QHash<QString, std::array<int, 6>> sums;
    const QJsonObject all = QJsonDocument::fromJson(json).object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        auto &s = sums[ratingKey(it.key())];
        for (int i = 1; i <= 5; ++i) {
            s[i] += o.value(QStringLiteral("star%1").arg(i)).toInt();
        }
    }
    QHash<QString, Rating> out;
    for (auto it = sums.cbegin(); it != sums.cend(); ++it) {
        int counts[6];
        int total = 0;
        for (int i = 0; i < 6; ++i) {
            counts[i] = it.value()[size_t(i)];
            total += i > 0 ? counts[i] : 0;
        }
        if (total > 0) {
            out.insert(it.key(), {averageStars(counts), total});
        }
    }
    return out;
}

bool saveRatingsCache(const QString &file, const QHash<QString, Rating> &ratings)
{
    QJsonObject o;
    for (auto it = ratings.cbegin(); it != ratings.cend(); ++it) {
        o.insert(it.key(), QJsonArray{it.value().average, it.value().count});
    }
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) < 0) {
        return false;
    }
    return f.commit();
}

QHash<QString, Rating> loadRatingsCache(const QString &file)
{
    QHash<QString, Rating> out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() == 2 && a.at(1).toInt() > 0) {
            out.insert(it.key(), {qBound(0.0, a.at(0).toDouble(), 5.0), a.at(1).toInt()});
        }
    }
    return out;
}

QDateTime ratingsCacheTime(const QString &file)
{
    const QFileInfo fi(file);
    return fi.exists() ? fi.lastModified() : QDateTime();
}

QByteArray reviewsRequestBody(const QString &appId, const QString &locale, int limit)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("app_id"), appId},
                                     {QStringLiteral("locale"), locale},
                                     {QStringLiteral("distro"), QStringLiteral("unknown")},
                                     {QStringLiteral("version"), QStringLiteral("unknown")},
                                     {QStringLiteral("user_hash"), QString(40, QLatin1Char('0'))},
                                     {QStringLiteral("limit"), limit}})
        .toJson(QJsonDocument::Compact);
}

QList<Review> parseReviews(const QByteArray &json)
{
    QList<Review> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        Review r;
        r.stars = qBound(0, int(o.value(QStringLiteral("rating")).toDouble() / 20.0 + 0.5), 5);
        r.summary = o.value(QStringLiteral("summary")).toString().trimmed();
        r.text = o.value(QStringLiteral("description")).toString().trimmed();
        r.author = o.value(QStringLiteral("user_display")).toString().trimmed();
        r.version = o.value(QStringLiteral("version")).toString().trimmed();
        r.date = QDateTime::fromSecsSinceEpoch(qint64(o.value(QStringLiteral("date_created")).toDouble()));
        if (r.stars > 0 && (!r.summary.isEmpty() || !r.text.isEmpty())) {
            out.append(r);
        }
    }
    return out;
}

QVariantMap reviewsToVariant(const QList<Review> &reviews, const QByteArray &breakdownJson)
{
    const QJsonObject b = QJsonDocument::fromJson(breakdownJson).object();
    int counts[6] = {0, 0, 0, 0, 0, 0};
    QVariantList bars;
    for (int i = 1; i <= 5; ++i) {
        counts[i] = b.value(QStringLiteral("star%1").arg(i)).toInt();
        bars.append(counts[i]);
    }
    QVariantList list;
    for (const Review &r : reviews) {
        list.append(
            QVariantMap{{QStringLiteral("stars"), r.stars},
                        {QStringLiteral("summary"), r.summary},
                        {QStringLiteral("text"), r.text},
                        {QStringLiteral("author"), r.author},
                        {QStringLiteral("version"), r.version},
                        {QStringLiteral("date"), r.date.isValid() ? r.date.date().toString(Qt::ISODate) : QString()}});
    }
    return {{QStringLiteral("average"), averageStars(counts)},
            {QStringLiteral("total"), counts[1] + counts[2] + counts[3] + counts[4] + counts[5]},
            {QStringLiteral("bars"), bars},
            {QStringLiteral("reviews"), list}};
}
} // namespace Wrangler

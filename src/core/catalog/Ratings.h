// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QVariantMap>

namespace Wrangler
{
// Ratings and reviews come from ODRS, the Open Desktop Ratings Service (odrs.gnome.org). It is what Flathub's apps are
// rated through and what GNOME Software and Discover show. Nobody here vouches for a review: it is what people wrote,
// shown as plain text and nothing else.
struct Rating {
    double average = 0; // 0 to 5
    int count = 0;
};

// One id for every spelling of an app: ODRS knows "org.mozilla.Firefox" and "org.mozilla.firefox.desktop" apart.
QString ratingKey(QString appId);
// The whole ratings table (`/ratings`): star counts per app id, merged across spellings, as averages.
QHash<QString, Rating> parseRatings(const QByteArray &json);
// Kept next to the index so rebuilding it does not need the network.
bool saveRatingsCache(const QString &file, const QHash<QString, Rating> &ratings);
QHash<QString, Rating> loadRatingsCache(const QString &file);
QDateTime ratingsCacheTime(const QString &file);

struct Review {
    QString author, summary, text, version;
    int stars = 0; // 1 to 5
    QDateTime date;
};
// What to POST to /fetch for an app's reviews. The user hash is the same for everyone, so a request says nothing about
// who sent it.
QByteArray reviewsRequestBody(const QString &appId, const QString &locale, int limit);
QList<Review> parseReviews(const QByteArray &json);
// The answer for the detail page: {average, total, bars: [count of 1 star .. 5 stars], reviews: [{...}]}.
QVariantMap reviewsToVariant(const QList<Review> &reviews, const QByteArray &breakdownJson);
inline constexpr auto OdrsBase = "https://odrs.gnome.org/1.0/reviews/api";
} // namespace Wrangler

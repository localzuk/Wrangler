// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/BrowseFilter.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <algorithm>

namespace Wrangler
{
namespace
{
QString familyOfToken(const QString &raw)
{
    const QString t = raw.trimmed().toLower();
    if (t.isEmpty()) {
        return {};
    }
    if (t.contains(QLatin1String("proprietary")) || t.contains(QLatin1String("commercial")) ||
        t.contains(QLatin1String("eula")) || t == QLatin1String("freeware") || t == QLatin1String("unfree")) {
        return QStringLiteral("proprietary");
    }
    if (t.contains(QLatin1String("agpl"))) {
        return QStringLiteral("agpl");
    }
    if (t.contains(QLatin1String("lgpl"))) {
        return QStringLiteral("lgpl");
    }
    if (t.contains(QLatin1String("gpl")) || t.contains(QLatin1String("gnu general public"))) {
        return QStringLiteral("gpl");
    }
    if (t.contains(QLatin1String("apache"))) {
        return QStringLiteral("apache");
    }
    if (t.contains(QLatin1String("mpl")) || t.contains(QLatin1String("mozilla public"))) {
        return QStringLiteral("mpl");
    }
    if (t.contains(QLatin1String("bsd"))) {
        return QStringLiteral("bsd");
    }
    if (t == QLatin1String("mit") || t.startsWith(QLatin1String("mit-")) || t.startsWith(QLatin1String("mit_")) ||
        t == QLatin1String("x11") || t == QLatin1String("isc")) {
        return QStringLiteral("mit");
    }
    if (t.startsWith(QLatin1String("cc0")) || t.contains(QLatin1String("unlicense")) ||
        t.contains(QLatin1String("public domain")) || t.contains(QLatin1String("public-domain")) ||
        t == QLatin1String("wtfpl") || t == QLatin1String("pd")) {
        return QStringLiteral("publicdomain");
    }
    return QStringLiteral("other");
}
} // namespace

QStringList licenseFamilies(const QString &license)
{
    QString text = license.trimmed();
    if (text.isEmpty()) {
        return {QStringLiteral("unknown")};
    }
    // A pacman "custom:Steam" or AppStream "LicenseRef-proprietary=URL": the part after = or : is only a pointer.
    text.remove(QRegularExpression(QStringLiteral("=\\S+")));
    QStringList out;
    const QStringList parts =
        text.split(QRegularExpression(QStringLiteral("\\s+(?:AND|OR|WITH)\\s+|[()&|]|\\s+and\\s+|\\s+or\\s+")),
                   Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        const QString f = familyOfToken(p);
        if (!f.isEmpty() && !out.contains(f)) {
            out << f;
        }
    }
    return out.isEmpty() ? QStringList{QStringLiteral("unknown")} : out;
}

QList<LicenseFamily> licenseFamilyList()
{
    auto tr = [](const char *s) { return QCoreApplication::translate("License", s); };
    return {{QStringLiteral("foss"), tr("Free and open source")},
            {QStringLiteral("proprietary"), tr("Proprietary")},
            {QStringLiteral("gpl"), tr("GPL")},
            {QStringLiteral("lgpl"), tr("LGPL")},
            {QStringLiteral("agpl"), tr("AGPL")},
            {QStringLiteral("mit"), tr("MIT / ISC")},
            {QStringLiteral("apache"), tr("Apache")},
            {QStringLiteral("bsd"), tr("BSD")},
            {QStringLiteral("mpl"), tr("MPL")},
            {QStringLiteral("publicdomain"), tr("Public domain / CC0")},
            {QStringLiteral("other"), tr("Other")},
            {QStringLiteral("unknown"), tr("Not stated")}};
}

QString licenseLabel(const QString &license)
{
    QString text = license.trimmed();
    text.remove(QRegularExpression(QStringLiteral("=\\S+")));
    text.replace(
        QRegularExpression(QStringLiteral("LicenseRef-proprietary\\S*"), QRegularExpression::CaseInsensitiveOption),
        QCoreApplication::translate("License", "Proprietary"));
    text.replace(QRegularExpression(QStringLiteral("LicenseRef-(\\S+)")), QStringLiteral("\\1"));
    return text;
}

bool licenseMatches(const QString &license, const QString &familyKey)
{
    if (familyKey.isEmpty()) {
        return true;
    }
    const QStringList fams = licenseFamilies(license);
    if (familyKey == QLatin1String("foss")) {
        // Free and open: it names a licence, and none of what it names is proprietary.
        return !fams.contains(QStringLiteral("proprietary")) && !fams.contains(QStringLiteral("unknown"));
    }
    return fams.contains(familyKey);
}

double averageStars(const int counts[6])
{
    int total = 0, sum = 0;
    for (int i = 1; i <= 5; ++i) {
        total += counts[i];
        sum += counts[i] * i;
    }
    return total > 0 ? double(sum) / total : 0.0;
}

bool BrowseFilter::passes(const CatalogApp &app) const
{
    if (sources != 0) {
        bool any = false;
        for (const CatalogEntry &e : app.members) {
            any = any || (sources & (1u << int(e.ref.source)));
        }
        if (!any) {
            return false;
        }
    }
    if (!license.isEmpty()) {
        bool any = false;
        for (const CatalogEntry &e : app.members) {
            any = any || licenseMatches(e.license, license);
        }
        if (!any) {
            return false;
        }
    }
    if (minRating > 0 && !(app.rating >= minRating - 1e-9 && app.ratingCount > 0)) {
        return false;
    }
    return true;
}

namespace
{
// Where an app sorts "by source": the first of its sources in Source order, among those the filter lets through.
int firstSource(const CatalogApp &app, quint32 sources)
{
    int first = 1000;
    for (const CatalogEntry &e : app.members) {
        if (sources == 0 || (sources & (1u << int(e.ref.source)))) {
            first = std::min(first, int(e.ref.source));
        }
    }
    return first;
}
} // namespace

void BrowseFilter::order(QList<CatalogApp> &apps, bool byNameWhenDefault) const
{
    auto byName = [](const CatalogApp &a, const CatalogApp &b) {
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    };
    switch (sort) {
    case Default:
        if (byNameWhenDefault) {
            std::stable_sort(apps.begin(), apps.end(), byName);
        }
        break;
    case Name:
        std::stable_sort(apps.begin(), apps.end(), byName);
        break;
    case Rating:
        std::stable_sort(apps.begin(), apps.end(), [&](const CatalogApp &a, const CatalogApp &b) {
            const bool ra = a.ratingCount > 0, rb = b.ratingCount > 0;
            if (ra != rb) {
                return ra; // rated before unrated
            }
            if (ra && !qFuzzyCompare(a.rating + 1, b.rating + 1)) {
                return a.rating > b.rating;
            }
            if (ra && a.ratingCount != b.ratingCount) {
                return a.ratingCount > b.ratingCount; // equally good: the one more people agree on first
            }
            return byName(a, b);
        });
        break;
    case NameReversed:
        std::stable_sort(apps.begin(), apps.end(),
                         [&](const CatalogApp &a, const CatalogApp &b) { return byName(b, a); });
        break;
    case BySource:
        std::stable_sort(apps.begin(), apps.end(), [&](const CatalogApp &a, const CatalogApp &b) {
            const int sa = firstSource(a, sources), sb = firstSource(b, sources);
            return sa != sb ? sa < sb : byName(a, b);
        });
        break;
    case Largest:
    case Smallest:
        std::stable_sort(apps.begin(), apps.end(), [&](const CatalogApp &a, const CatalogApp &b) {
            if ((a.size > 0) != (b.size > 0)) {
                return a.size > 0; // known before unknown, either way round
            }
            if (a.size != b.size) {
                return sort == Largest ? a.size > b.size : a.size < b.size;
            }
            return byName(a, b);
        });
        break;
    case Reviews:
        std::stable_sort(apps.begin(), apps.end(), [&](const CatalogApp &a, const CatalogApp &b) {
            if (a.ratingCount != b.ratingCount) {
                return a.ratingCount > b.ratingCount;
            }
            return byName(a, b);
        });
        break;
    }
}
} // namespace Wrangler

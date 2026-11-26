// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/Matcher.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace Wrangler
{
// How the user narrows and orders what Browse and search show.
struct BrowseFilter {
    enum Sort {
        Default,  // search: best match first; a category: A to Z
        Name,     // A to Z
        Rating,   // best rated first; apps nobody rated come last
        Reviews,  // most reviewed first
        BySource, // pacman, AUR, Flatpak, Snap, AppImage, Steam; A to Z within each
        Largest,  // by installed size; apps whose size no source states come last
        Smallest,
        NameReversed // Z to A
    };
    quint32 sources = 0;  // bit N = Source N; 0: every source
    QString license;      // a licence family key (see licenseFamilies()); empty: any
    double minRating = 0; // average stars, 0 to 5; an app without a rating never passes a minimum above 0
    Sort sort = Default;

    bool active() const { return sources != 0 || !license.isEmpty() || minRating > 0 || sort != Default; }
    // Sources to look in: the ones the user switched on in Settings, narrowed by this filter.
    quint32 effectiveSources(quint32 enabled) const { return sources == 0 ? enabled : (enabled & sources); }
    bool passes(const CatalogApp &app) const;
    // Orders `apps` in place. `byNameWhenDefault`: a category list is A to Z, a search keeps its relevance order.
    void order(QList<CatalogApp> &apps, bool byNameWhenDefault) const;
};

// A licence sorted into a family the user can pick, whatever the packager wrote: "GPL-3.0-or-later", "GPL3",
// "MIT AND Apache-2.0", "LicenseRef-proprietary=https://…". An expression can name several families.
QStringList licenseFamilies(const QString &license);
struct LicenseFamily {
    QString key, name;
};
// The families offered in the filter, in display order. "foss" is the umbrella for anything free and open.
QList<LicenseFamily> licenseFamilyList();
// The licence as a person reads it: "Proprietary" for a LicenseRef-proprietary with its address cut off, the SPDX
// expression otherwise.
QString licenseLabel(const QString &license);
bool licenseMatches(const QString &license, const QString &familyKey);
// Stars from ODRS-style counts (index 1 to 5): the mean, or 0 when nobody rated.
double averageStars(const int counts[6]);
} // namespace Wrangler

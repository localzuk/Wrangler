// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Item.h"

#include <QStringList>

namespace Wrangler
{
// Something that can be installed. One per source: the same app available from pacman, Flatpak and snap is three
// entries, which the Matcher then groups into one card.
struct CatalogEntry {
    ItemRef ref;  // native: package name; Flatpak: "app/<id>/<arch>/<branch>"; snap: snap name; AppImage: hub id
    QString name; // display name
    QString summary;
    QString appstreamId; // without a ".desktop" suffix
    QString launchable;  // desktop file id, e.g. org.kde.krita.desktop
    QString version;
    qint64 installedSize = 0;
    qint64 downloadSize = 0;
    QString origin; // repo / remote / channel
    QStringList categories;
    QString keywords;
    QString icon; // icon theme name
    QString publisher;
    QString confinement; // snap: strict / classic / devmode
    QString base;        // snap base; AUR: the package base the git interface is keyed by
    QString url;         // AppImage hub: where to find it; native: the project's homepage (pacman's URL)
    bool hasAppData = false;
    QString license;     // SPDX expression or whatever the packager wrote; empty when not stated
    double rating = 0;   // average stars, 0 to 5, from ODRS; 0 with ratingCount 0: nobody rated
    int ratingCount = 0; // how many people rated it
    qint64 released = 0; // when the newest release AppStream lists came out (Unix time); 0: not stated
    QString details;     // one line of extra facts on the card (AUR: votes, popularity, flags)
    QString homepage;    // the project's own homepage as this source states it; the Matcher compares them

    QString key() const { return QString::number(int(ref.source)) + QLatin1Char(':') + ref.id; }
};
} // namespace Wrangler

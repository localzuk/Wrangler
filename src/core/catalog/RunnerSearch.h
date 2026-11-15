// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QString>

namespace Wrangler
{
// What the KRunner plugin shows for a typed query. Kept in the core so it is testable without KRunner or a session
// bus, and strictly offline: it only reads the catalogue index that Wrangler built, never the network.
struct RunnerHit {
    QString key; // CatalogApp::key
    QString title;
    QString subtitle; // "Flatpak, Snap · short summary"
    QString icon;
    double relevance = 0; // 0..1
};

// Queries shorter than 3 characters, or an absent index, give nothing.
QList<RunnerHit> runnerSearch(const QString &indexPath, const QString &query, int maxHits = 6);

// What `wrangler --page` is given to open the source chooser for a hit (it searches by display name).
QString runnerPageArgument(const RunnerHit &hit);
} // namespace Wrangler

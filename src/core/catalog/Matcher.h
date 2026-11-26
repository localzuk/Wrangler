// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"

#include <QHash>
#include <QSet>

namespace Wrangler
{
// One app as the user sees it, possibly available from several sources.
struct CatalogApp {
    QString key; // AppStream id, or "name:<normalised name>"
    QString name, summary, icon, publisher;
    QStringList categories;
    QString license;   // the first licence any member states
    double rating = 0; // of the most rated member (ratings follow the AppStream id, so members mostly agree)
    int ratingCount = 0;
    qint64 size = 0;     // installed size of the smallest copy any source states; 0: none does
    qint64 released = 0; // the newest release date any member states
    QString appstreamId; // the first member's AppStream id, which reviews are fetched by
    QList<CatalogEntry> members;
    QHash<QString, double> confidence; // member key -> 1.0 certain, lower for "probably the same app"
    bool uncertain() const;
};

// Groups catalogue entries that are the same app, from strongest evidence to weakest:
//   1. the same AppStream id  2. the same desktop launchable  3. the curated snap map / a snap's own common-ids
//   4. the same normalised name (flagged "probably")
// The user can overrule any of it: split an entry out, or merge two.
class Matcher
{
  public:
    struct Overrides {
        QSet<QString> split;                  // entry keys that never join a group
        QList<QPair<QString, QString>> merge; // entry key pairs that always do
    };

    explicit Matcher(const QHash<QString, QString> &snapMap = defaultSnapMap(), const Overrides &overrides = {});
    static QHash<QString, QString> defaultSnapMap(); // from data/snap-appstream-map.yaml
    // Apps in the order their best-ranked member first appeared in `entries`.
    QList<CatalogApp> group(const QList<CatalogEntry> &entries) const;

  private:
    QHash<QString, QString> m_snapMap;
    Overrides m_overrides;
};
} // namespace Wrangler

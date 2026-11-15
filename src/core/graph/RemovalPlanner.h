// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "graph/SystemGraph.h"

namespace Wrangler
{
struct RemovalPreview {
    QList<int> toRemove;     // targets first, then dependencies only they kept alive
    QList<int> keptShared;   // things the removed items need that other items still need, so they stay
    QList<int> blockedBy;    // installed items that still need something being removed
    QList<int> blockedNeeds; // parallel to blockedBy: which removed item each one needs
    qint64 freedSize = 0;
    bool withDependencies = false;
    bool alsoConfig = false;
    bool blocked() const { return !blockedBy.isEmpty(); }
};

// What removing `targets` really does, using the same rules pacman -Rs applies: hard dependencies keep a
// package installed, optional ones never do, and orphans still count as installed. With
// `withDependencies`, anything only the removed items kept alive goes too. Nothing is changed.
RemovalPreview planRemoval(const SystemGraph &graph, const QList<int> &targets, bool withDependencies, bool alsoConfig);
} // namespace Wrangler

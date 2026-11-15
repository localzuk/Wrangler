// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Item.h"

#include <QHash>
#include <QList>

namespace Wrangler
{
// All installed items from every source in one directed graph. A virtual ROOT points at every
// explicitly installed item, so dominators answer "what does only this app need?".
// An edge A -> B means "A needs B". Optional dependencies are kept aside and never count as reachability.
class SystemGraph
{
  public:
    struct Link {
        int node = -1;
        EdgeType type = EdgeType::Depends;
        QString label;
    };
    struct Footprint {
        qint64 ownSize = 0;
        qint64 exclusiveSize = 0; // own size plus everything only this item keeps alive
        int exclusiveCount = 0;   // items freed by removing it, including itself
        int reachableCount = 0;   // everything it needs, directly or not, excluding itself
        int sharedCount = 0;      // reachable but also needed by something else
        qint64 sharedSize = 0;
    };

    SystemGraph() = default;
    static SystemGraph build(const Inventory &inventory);

    int nodeCount() const { return int(m_items.size()); }
    int root() const { return nodeCount(); }
    int indexOf(const ItemRef &ref) const { return m_index.value(ref, -1); }
    const Item &item(int node) const { return m_items.at(node); }

    // Recomputes dominators, sizes and distances from ROOT. Called by build(); public for benchmarks.
    void rebuildDominators();

    bool isReachable(int node) const { return m_dist.value(node, -1) >= 0; }
    // Not reachable from ROOT by hard dependencies: nothing the user chose needs it.
    bool isOrphan(int node) const { return !isReachable(node); }
    QList<int> orphans() const;
    // Only kept alive by an optional dependency of something else.
    bool keptByOptionalOnly(int node) const;

    // Immediate dominator, or -1 when only ROOT dominates it (or it is unreachable).
    int idom(int node) const;
    // Everything removing `node` would free (its dominated set, including itself), in no particular order.
    QList<int> dominated(int node) const;
    Footprint footprint(int node) const;
    qint64 exclusiveSize(int node) const { return m_exclSize.value(node); }
    int exclusiveCount(int node) const { return m_exclCount.value(node); }

    QList<Link> dependencies(int node) const; // what `node` needs (hard and optional)
    QList<Link> dependents(int node) const;   // what needs `node`

    // Shortest chains ROOT -> ... -> node, each starting at an item the user chose. Empty for orphans.
    QList<QList<int>> whyChains(int node, int maxChains = 3) const;

    // Hard-dependency adjacency for traversals (no duplicates removed).
    const QList<int> &hardOut(int node) const { return m_out.at(node); }
    const QList<int> &hardIn(int node) const { return m_in.at(node); }

  private:
    QList<Item> m_items;
    QHash<ItemRef, int> m_index;
    QList<QList<int>> m_out; // size n+1; index n is ROOT
    QList<QList<int>> m_in;
    QList<QList<Link>> m_links;     // all outgoing links, with types
    QList<QList<Link>> m_backLinks; // all incoming links
    QList<int> m_idom;              // -2 unreachable, n = ROOT
    QList<qint64> m_exclSize;
    QList<int> m_exclCount;
    QList<int> m_dist;
    QList<QList<int>> m_domChildren;
};
} // namespace Wrangler

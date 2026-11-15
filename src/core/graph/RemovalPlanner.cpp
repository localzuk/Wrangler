// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/RemovalPlanner.h"

#include <QSet>

namespace Wrangler
{
RemovalPreview planRemoval(const SystemGraph &g, const QList<int> &targets, bool withDependencies, bool alsoConfig)
{
    RemovalPreview p;
    p.withDependencies = withDependencies;
    p.alsoConfig = alsoConfig;

    QSet<int> removed;
    for (int t : targets) {
        if (t >= 0 && t < g.nodeCount() && !removed.contains(t)) {
            removed.insert(t);
            p.toRemove.append(t);
        }
    }

    if (withDependencies) {
        // Everything still reachable from what stays installed: chosen items and unrequired orphans are roots.
        const int n = g.nodeCount();
        QList<char> alive(n, 0);
        QList<int> stack;
        for (int v = 0; v < n; ++v) {
            if (!removed.contains(v) && (g.item(v).explicitlyInstalled || (g.isOrphan(v) && g.hardIn(v).isEmpty()))) {
                alive[v] = 1;
                stack.append(v);
            }
        }
        while (!stack.isEmpty()) {
            const int v = stack.takeLast();
            for (int w : g.hardOut(v)) {
                if (!alive[w] && !removed.contains(w)) {
                    alive[w] = 1;
                    stack.append(w);
                }
            }
        }
        // Freed = was only kept by the removed set. Keep a stable, readable order: by distance from the targets.
        QList<int> frontier = p.toRemove;
        for (int fi = 0; fi < frontier.size(); ++fi) {
            for (int w : g.hardOut(frontier.at(fi))) {
                if (!alive[w] && !removed.contains(w)) {
                    removed.insert(w);
                    p.toRemove.append(w);
                    frontier.append(w);
                }
            }
        }
    }

    QSet<int> kept;
    QSet<QPair<int, int>> blocks;
    for (int r : std::as_const(p.toRemove)) {
        p.freedSize += g.item(r).installedSize;
        for (int dep : g.hardOut(r)) {
            if (!removed.contains(dep) && !kept.contains(dep)) {
                kept.insert(dep);
                p.keptShared.append(dep);
            }
        }
        for (int needer : g.hardIn(r)) {
            if (needer == g.root() || removed.contains(needer) || blocks.contains({needer, r})) {
                continue;
            }
            // A dependency with several possible providers is still met if one of them stays.
            bool alternative = false;
            QString label;
            for (const auto &l : g.dependencies(needer)) {
                if (l.node == r && l.type != EdgeType::OptDepends && !l.label.isEmpty()) {
                    label = l.label;
                }
            }
            if (!label.isEmpty()) {
                for (const auto &l : g.dependencies(needer)) {
                    if (l.label == label && l.type != EdgeType::OptDepends && !removed.contains(l.node)) {
                        alternative = true;
                    }
                }
            }
            if (alternative) {
                continue;
            }
            blocks.insert({needer, r});
            p.blockedBy.append(needer);
            p.blockedNeeds.append(r);
        }
    }
    return p;
}
} // namespace Wrangler

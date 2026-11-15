// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/EgoGraph.h"

#include <QHash>

#include <algorithm>

namespace Wrangler
{
namespace
{
struct Builder {
    const SystemGraph &g;
    const EgoOptions &opt;
    EgoGraph out;
    QHash<int, int> indexOfNode;
    QSet<QPair<int, int>> edgeSeen;

    int add(int node)
    {
        auto it = indexOfNode.constFind(node);
        if (it != indexOfNode.constEnd()) {
            return *it;
        }
        if (out.nodes.size() >= opt.maxNodes) {
            out.truncated = true;
            return -1;
        }
        const int idx = int(out.nodes.size());
        out.nodes.append({node, 0, {}, false});
        indexOfNode.insert(node, idx);
        return idx;
    }

    void addEdge(int from, int to, const SystemGraph::Link &l)
    {
        if (from < 0 || to < 0 || edgeSeen.contains({from, to})) {
            return;
        }
        edgeSeen.insert({from, to});
        out.edges.append({from, to, l.type, l.label});
    }

    void expand(int center, bool dependencies)
    {
        QList<std::pair<int, int>> frontier{{center, 0}};
        QSet<int> visited{center};
        for (int fi = 0; fi < frontier.size(); ++fi) {
            const auto [v, depth] = frontier.at(fi);
            if (depth >= opt.depth) {
                continue;
            }
            QList<SystemGraph::Link> links = dependencies ? g.dependencies(v) : g.dependents(v);
            if (!opt.includeOptional) {
                links.removeIf([](const SystemGraph::Link &l) { return l.type == EdgeType::OptDepends; });
            }
            // One link per neighbour, biggest first so what's shown is what matters.
            QHash<int, SystemGraph::Link> unique;
            for (const auto &l : links) {
                if (!unique.contains(l.node) || l.type != EdgeType::OptDepends) {
                    unique.insert(l.node, l);
                }
            }
            links = unique.values();
            std::stable_sort(links.begin(), links.end(), [&](const auto &a, const auto &b) {
                return g.item(a.node).installedSize != g.item(b.node).installedSize
                           ? g.item(a.node).installedSize > g.item(b.node).installedSize
                           : a.node < b.node;
            });

            const QString moreKey =
                QString::number(v) + QLatin1Char(':') + (dependencies ? QLatin1Char('d') : QLatin1Char('r'));
            const bool open = opt.expanded.contains(moreKey);
            const int shown = open ? int(links.size()) : std::min<int>(opt.fanout, int(links.size()));
            const int vi = add(v);
            for (int i = 0; i < shown; ++i) {
                const int wi = add(links.at(i).node);
                if (dependencies) {
                    addEdge(vi, wi, links.at(i));
                } else {
                    addEdge(wi, vi, links.at(i));
                }
                if (!visited.contains(links.at(i).node)) {
                    visited.insert(links.at(i).node);
                    frontier.append({links.at(i).node, depth + 1});
                }
            }
            if (shown < links.size()) {
                const int mi = int(out.nodes.size());
                out.nodes.append({-1, int(links.size()) - shown, moreKey, false});
                SystemGraph::Link dashed{-1, EdgeType::OptDepends, {}};
                if (dependencies) {
                    out.edges.append({vi, mi, dashed.type, dashed.label});
                } else {
                    out.edges.append({mi, vi, dashed.type, dashed.label});
                }
            }
        }
    }
};
} // namespace

EgoGraph buildEgoGraph(const SystemGraph &graph, int center, const EgoOptions &options)
{
    Builder b{graph, options, {}, {}, {}};
    if (center < 0 || center >= graph.nodeCount()) {
        return {};
    }
    const int ci = b.add(center);
    b.out.nodes[ci].center = true;
    if (options.direction != EgoOptions::Dependents) {
        b.expand(center, true);
    }
    if (options.direction != EgoOptions::Dependencies) {
        b.expand(center, false);
    }
    return b.out;
}
} // namespace Wrangler

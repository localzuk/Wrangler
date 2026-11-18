// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/SystemGraph.h"

#include <QSet>

#include <algorithm>

namespace Wrangler
{
namespace
{
// Items the user chose, plus everything a game launcher manages: its games, and the runtimes behind them. Those are
// needed by games in ways Wrangler cannot see, so they are never offered as orphans.
bool isRoot(const Item &it)
{
    return it.explicitlyInstalled || it.ref.source == Source::Game || it.ref.source == Source::Container ||
           it.ref.source == Source::Unmanaged;
}
} // namespace

namespace
{
bool isHard(EdgeType t)
{
    return t != EdgeType::OptDepends && t != EdgeType::MakeDepends && t != EdgeType::Provides;
}
} // namespace

SystemGraph SystemGraph::build(const Inventory &inv)
{
    SystemGraph g;
    g.m_items = inv.items;
    const int n = int(g.m_items.size());
    for (int i = 0; i < n; ++i) {
        g.m_index.insert(g.m_items.at(i).ref, i);
    }
    g.m_out.resize(n + 1);
    g.m_in.resize(n + 1);
    g.m_links.resize(n + 1);
    g.m_backLinks.resize(n + 1);

    for (const Edge &e : inv.edges) {
        const int a = g.m_index.value(e.from, -1);
        const int b = g.m_index.value(e.to, -1);
        if (a < 0 || b < 0 || a == b) {
            continue;
        }
        g.m_links[a].append({b, e.type, e.label});
        g.m_backLinks[b].append({a, e.type, e.label});
        if (isHard(e.type)) {
            g.m_out[a].append(b);
            g.m_in[b].append(a);
        }
    }
    for (int i = 0; i < n; ++i) {
        if (isRoot(g.m_items.at(i))) {
            g.m_out[n].append(i);
            g.m_in[i].append(n);
        }
    }
    g.rebuildDominators();
    return g;
}

void SystemGraph::rebuildDominators()
{
    const int n = nodeCount();
    const int R = n; // ROOT
    const int total = n + 1;

    // BFS distance over hard dependencies from the items the user chose: drives orphans and "why installed".
    m_dist.assign(total, -1);
    QList<int> queue{R};
    m_dist[R] = 0;
    for (int qi = 0; qi < queue.size(); ++qi) {
        const int v = queue.at(qi);
        for (int w : m_out.at(v)) {
            if (m_dist[w] < 0) {
                m_dist[w] = m_dist[v] + 1;
                queue.append(w);
            }
        }
    }

    // Dominator graph. It mirrors what pacman -Rs sees: only hard dependencies keep a package installed
    // (optional ones never block removal). Orphans nothing requires are still installed, so they are roots too;
    // whatever hangs below them stays alive through them, exactly as it does for pacman.
    QList<QList<int>> dout(total), din(total);
    for (int v = 0; v < n; ++v) {
        for (const Link &l : m_links.at(v)) {
            if (isHard(l.type)) {
                dout[v].append(l.node);
                din[l.node].append(v);
            }
        }
    }
    for (int v = 0; v < n; ++v) {
        if (isRoot(m_items.at(v)) || (m_dist.at(v) < 0 && m_in.at(v).isEmpty())) {
            dout[R].append(v);
            din[v].append(R);
        }
    }

    // Iterative DFS numbering from ROOT.
    QList<int> dfn(total, -1), vertex, parent(total, -1);
    vertex.reserve(total);
    {
        QList<std::pair<int, int>> stack; // node, next child index
        dfn[R] = 0;
        vertex.append(R);
        stack.append({R, 0});
        while (!stack.isEmpty()) {
            auto &[v, ci] = stack.last();
            if (ci < dout.at(v).size()) {
                const int w = dout.at(v).at(ci++);
                if (dfn[w] < 0) {
                    dfn[w] = int(vertex.size());
                    parent[w] = v;
                    vertex.append(w);
                    stack.append({w, 0});
                }
            } else {
                stack.removeLast();
            }
        }
    }
    const int reach = int(vertex.size());

    // Lengauer-Tarjan with path compression, working in DFS-number space.
    QList<int> semi(total), ancestor(total, -1), label(total), dom(total, -1);
    for (int v = 0; v < total; ++v) {
        semi[v] = dfn[v];
        label[v] = v;
    }
    QList<QList<int>> bucket(total);

    auto compress = [&](auto &&self, int v) -> void {
        // Iterative would be safer for deep chains, but compress depth is bounded by the DFS tree depth; use explicit
        // stack.
        QList<int> chain;
        for (int x = v; ancestor[ancestor[x]] != -1; x = ancestor[x]) {
            chain.append(x);
        }
        for (int i = int(chain.size()) - 1; i >= 0; --i) {
            const int x = chain.at(i);
            const int a = ancestor[x];
            if (semi[label[a]] < semi[label[x]]) {
                label[x] = label[a];
            }
            ancestor[x] = ancestor[a];
        }
        Q_UNUSED(self)
    };
    auto eval = [&](int v) {
        if (ancestor[v] == -1) {
            return v;
        }
        compress(compress, v);
        return label[v];
    };

    for (int i = reach - 1; i >= 1; --i) {
        const int w = vertex.at(i);
        for (int v : din.at(w)) {
            if (dfn[v] < 0) {
                continue; // unreachable predecessor
            }
            const int u = eval(v);
            semi[w] = std::min(semi[w], semi[u]);
        }
        bucket[vertex.at(semi[w])].append(w);
        const int p = parent[w];
        ancestor[w] = p; // link
        for (int v : bucket[p]) {
            const int u = eval(v);
            dom[v] = semi[u] < semi[v] ? u : p;
        }
        bucket[p].clear();
    }
    for (int i = 1; i < reach; ++i) {
        const int w = vertex.at(i);
        if (dom[w] != vertex.at(semi[w])) {
            dom[w] = dom[dom[w]];
        }
    }

    m_idom.assign(total, -2);
    m_domChildren.assign(total, {});
    for (int i = 1; i < reach; ++i) {
        const int w = vertex.at(i);
        m_idom[w] = dom[w];
        m_domChildren[dom[w]].append(w);
    }

    // Subtree sums, children before parents.
    m_exclSize.assign(total, 0);
    m_exclCount.assign(total, 0);
    for (int i = 0; i < reach; ++i) {
        const int w = vertex.at(i);
        if (w != R) {
            m_exclSize[w] = m_items.at(w).installedSize;
            m_exclCount[w] = 1;
        }
    }
    for (int i = reach - 1; i >= 1; --i) {
        const int w = vertex.at(i);
        m_exclSize[dom[w]] += m_exclSize[w];
        m_exclCount[dom[w]] += m_exclCount[w];
    }
}

QList<int> SystemGraph::orphans() const
{
    QList<int> out;
    for (int i = 0; i < nodeCount(); ++i) {
        if (isOrphan(i)) {
            out.append(i);
        }
    }
    return out;
}

bool SystemGraph::keptByOptionalOnly(int node) const
{
    if (!isOrphan(node)) {
        return false;
    }
    for (const Link &l : m_backLinks.at(node)) {
        if (l.type == EdgeType::OptDepends && l.node != node) {
            return true;
        }
    }
    return false;
}

int SystemGraph::idom(int node) const
{
    const int d = m_idom.value(node, -2);
    return (d < 0 || d == root()) ? -1 : d;
}

QList<int> SystemGraph::dominated(int node) const
{
    QList<int> out;
    if (m_idom.value(node, -2) == -2) {
        return out;
    }
    QList<int> stack{node};
    while (!stack.isEmpty()) {
        const int v = stack.takeLast();
        out.append(v);
        stack += m_domChildren.at(v);
    }
    return out;
}

SystemGraph::Footprint SystemGraph::footprint(int node) const
{
    Footprint f;
    f.ownSize = m_items.at(node).installedSize;
    f.exclusiveSize = m_exclSize.at(node);
    f.exclusiveCount = m_exclCount.at(node);
    const QList<int> dom = dominated(node);
    const QSet<int> domSet(dom.begin(), dom.end());

    QList<char> seen(nodeCount() + 1, 0);
    QList<int> stack{node};
    seen[node] = 1;
    while (!stack.isEmpty()) {
        const int v = stack.takeLast();
        for (int w : m_out.at(v)) {
            if (!seen[w]) {
                seen[w] = 1;
                stack.append(w);
                ++f.reachableCount;
                if (!domSet.contains(w)) {
                    ++f.sharedCount;
                    f.sharedSize += m_items.at(w).installedSize;
                }
            }
        }
    }
    return f;
}

QList<SystemGraph::Link> SystemGraph::dependencies(int node) const
{
    return m_links.value(node);
}

QList<SystemGraph::Link> SystemGraph::dependents(int node) const
{
    return m_backLinks.value(node);
}

QList<QList<int>> SystemGraph::whyChains(int node, int maxChains) const
{
    QList<QList<int>> chains;
    const int d = m_dist.value(node, -1);
    if (d < 1) {
        return chains;
    }
    // Walk back along predecessors one BFS layer closer to ROOT; DFS keeps the first chains found.
    QList<int> path{node};
    auto walk = [&](auto &&self, int v) -> void {
        if (chains.size() >= maxChains) {
            return;
        }
        if (m_dist.at(v) == 1) {
            QList<int> chain = path;
            std::reverse(chain.begin(), chain.end());
            chains.append(chain);
            return;
        }
        QList<int> preds;
        for (int p : m_in.at(v)) {
            if (p != root() && m_dist.at(p) == m_dist.at(v) - 1) {
                preds.append(p);
            }
        }
        // Prefer well-known parents: bigger packages first reads as more informative.
        std::stable_sort(preds.begin(), preds.end(),
                         [&](int a, int b) { return m_items.at(a).installedSize > m_items.at(b).installedSize; });
        for (int p : preds) {
            path.append(p);
            self(self, p);
            path.removeLast();
            if (chains.size() >= maxChains) {
                return;
            }
        }
    };
    walk(walk, node);
    return chains;
}
} // namespace Wrangler

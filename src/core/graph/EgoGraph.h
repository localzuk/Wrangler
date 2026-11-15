// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "graph/SystemGraph.h"

#include <QSet>

namespace Wrangler
{
struct EgoOptions {
    enum Direction { Dependencies, Dependents, Both };
    Direction direction = Both;
    int depth = 2;
    int fanout = 10;    // neighbours shown per node before the rest collapse into "+N more"
    int maxNodes = 250; // beyond this the graph is truncated and a list view is the better choice
    bool includeOptional = true;
    QSet<QString> expanded; // "<node>:<dir>" pairs the user opened, see EgoNode::moreKey
};

struct EgoNode {
    int node = -1;       // SystemGraph index; -1 for a "+N more" placeholder
    int hiddenCount = 0; // placeholder only
    QString moreKey;     // placeholder only: "<owner>:<dir>", pass back in EgoOptions::expanded
    bool center = false;
};

struct EgoEdge {
    int from = 0; // indexes into EgoGraph::nodes; an edge means "from needs to"
    int to = 0;
    EdgeType type = EdgeType::Depends;
    QString label;
};

struct EgoGraph {
    QList<EgoNode> nodes;
    QList<EgoEdge> edges;
    bool truncated = false;
};

// Neighbourhood of `center`: what it needs and/or what needs it, a few levels deep, with high fan-out collapsed.
EgoGraph buildEgoGraph(const SystemGraph &graph, int center, const EgoOptions &options);
} // namespace Wrangler

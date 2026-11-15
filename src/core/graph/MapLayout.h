// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QRectF>
#include <QString>
#include <QVariantMap>

namespace Wrangler
{
// Hierarchy for the Map page: source > category > item, each weighted by size.
struct MapTree {
    struct Node {
        QString name;
        QString key; // item refKey for leaves, empty otherwise
        double value = 0;
        int source = -1;
        int parent = -1;
        int depth = 0;
        QList<int> children; // sorted by value, biggest first
    };
    QList<Node> nodes; // [0] is the root

    // Accepts {name, value, key?, source?, children:[...]} as produced by ItemListModel::mapTree().
    static MapTree fromVariant(const QVariantMap &root);
    QList<int> pathTo(int node) const; // root ... node
};

struct TreemapCell {
    int node = 0;
    int level = 0; // 0 = direct children of the focus
    QRectF rect;
};
// Squarified treemap of `focus`'s subtree. Parents come before their children in the result.
QList<TreemapCell> treemapLayout(const MapTree &tree, int focus, const QRectF &area, int levels,
                                 double headerHeight = 16, double padding = 2);

struct SunburstArc {
    int node = 0;
    int level = 0;    // 0 = ring next to the centre
    double start = 0; // radians, clockwise from 12 o'clock
    double span = 0;
};
// Rings for `focus`'s descendants. Arcs narrower than `minSpan` radians are dropped.
QList<SunburstArc> sunburstLayout(const MapTree &tree, int focus, int levels, double minSpan = 0.004);
} // namespace Wrangler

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

// How much of its parent each of `values` is given, adding up to 1. To scale, that is simply its part of the total.
// Balanced keeps the order of sizes but draws big ones less big (by square root) and lets none of three or more take
// over the picture, so that one huge group, usually games or containers, leaves the rest readable.
QList<double> mapShares(const QList<double> &values, bool balanced);
constexpr double MapLargestShare = 0.4; // balanced: with three or more, no block gets more than this

struct TreemapCell {
    int node = 0;
    int level = 0; // 0 = direct children of the focus
    QRectF rect;
};
// Squarified treemap of `focus`'s subtree. Parents come before their children in the result.
QList<TreemapCell> treemapLayout(const MapTree &tree, int focus, const QRectF &area, int levels,
                                 double headerHeight = 16, double padding = 2, bool balanced = false);

struct SunburstArc {
    int node = 0;
    int level = 0;    // 0 = ring next to the centre
    double start = 0; // radians, clockwise from 12 o'clock
    double span = 0;
};
// Rings for `focus`'s descendants. Arcs narrower than `minSpan` radians are dropped.
QList<SunburstArc> sunburstLayout(const MapTree &tree, int focus, int levels, double minSpan = 0.004,
                                  bool balanced = false);
} // namespace Wrangler

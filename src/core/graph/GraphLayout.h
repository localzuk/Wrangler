// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

namespace Wrangler
{
struct GraphLayoutResult {
    bool ok = false;
    QString error;
    QSizeF size;
    QList<QRectF> nodeRects;          // one per input node, in points, y down
    QList<QList<QPointF>> edgePoints; // one per input edge: cubic Bezier points (3n+1), tail to head
};

// Layered layout via Graphviz `dot`. Only coordinates are taken from Graphviz; drawing is ours.
// Node sizes are in points. Thread-safe (Graphviz context setup is serialised).
GraphLayoutResult layoutGraph(const QList<QSizeF> &nodeSizes, const QList<QPair<int, int>> &edges, bool leftToRight);
} // namespace Wrangler

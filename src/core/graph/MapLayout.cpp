// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/MapLayout.h"

#include <algorithm>
#include <cmath>

namespace Wrangler
{
namespace
{
int addNode(MapTree &t, const QVariantMap &m, int parent, int depth)
{
    const int idx = int(t.nodes.size());
    MapTree::Node n;
    n.name = m.value(QStringLiteral("name")).toString();
    n.key = m.value(QStringLiteral("key")).toString();
    n.value = m.value(QStringLiteral("value")).toDouble();
    n.source = m.value(QStringLiteral("source"), -1).toInt();
    n.parent = parent;
    n.depth = depth;
    t.nodes.append(n);
    const QVariantList kids = m.value(QStringLiteral("children")).toList();
    QList<int> ids;
    for (const QVariant &k : kids) {
        ids.append(addNode(t, k.toMap(), idx, depth + 1));
    }
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return t.nodes.at(a).value > t.nodes.at(b).value; });
    t.nodes[idx].children = ids;
    return idx;
}

double worst(const QList<double> &row, double side)
{
    double sum = 0, mx = 0, mn = 1e300;
    for (double v : row) {
        sum += v;
        mx = std::max(mx, v);
        mn = std::min(mn, v);
    }
    if (sum <= 0 || side <= 0) {
        return 1e300;
    }
    const double s2 = side * side, sum2 = sum * sum;
    return std::max(s2 * mx / sum2, sum2 / (s2 * mn));
}

// Squarify `ids` (values already scaled to area units, descending) into `rect`.
void squarify(const QList<int> &ids, const QList<double> &areas, QRectF rect, QList<std::pair<int, QRectF>> &out)
{
    int i = 0;
    while (i < ids.size() && rect.width() > 0.5 && rect.height() > 0.5) {
        const bool horizontal = rect.width() >= rect.height(); // lay the row along the short side
        const double side = horizontal ? rect.height() : rect.width();
        QList<double> row;
        int j = i;
        while (j < ids.size()) {
            QList<double> next = row;
            next.append(areas.at(j));
            if (!row.isEmpty() && worst(next, side) > worst(row, side)) {
                break;
            }
            row = next;
            ++j;
        }
        double rowSum = 0;
        for (double a : row) {
            rowSum += a;
        }
        const double thickness = side > 0 ? rowSum / side : 0;
        double pos = 0;
        for (int k = i; k < j; ++k) {
            const double len = rowSum > 0 ? areas.at(k) / rowSum * side : 0;
            out.append({ids.at(k), horizontal ? QRectF(rect.x(), rect.y() + pos, thickness, len)
                                              : QRectF(rect.x() + pos, rect.y(), len, thickness)});
            pos += len;
        }
        rect = horizontal ? QRectF(rect.x() + thickness, rect.y(), rect.width() - thickness, rect.height())
                          : QRectF(rect.x(), rect.y() + thickness, rect.width(), rect.height() - thickness);
        i = j;
    }
}

void layoutLevel(const MapTree &t, int node, const QRectF &rect, int level, int levels, double header, double pad,
                 bool balanced, QList<TreemapCell> &out)
{
    const MapTree::Node &n = t.nodes.at(node);
    QList<int> ids;
    QList<double> values;
    for (int c : n.children) {
        if (t.nodes.at(c).value > 0) {
            ids.append(c);
            values.append(t.nodes.at(c).value);
        }
    }
    if (ids.isEmpty()) {
        return;
    }
    QList<double> areas = mapShares(values, balanced);
    for (double &a : areas) {
        a *= rect.width() * rect.height();
    }
    QList<std::pair<int, QRectF>> cells;
    squarify(ids, areas, rect, cells);
    for (const auto &[c, r] : cells) {
        out.append({c, level, r});
        if (level + 1 < levels && !t.nodes.at(c).children.isEmpty() && r.width() > 3 * pad + 20 &&
            r.height() > header + 3 * pad + 10) {
            layoutLevel(t, c, QRectF(r.x() + pad, r.y() + header, r.width() - 2 * pad, r.height() - header - pad),
                        level + 1, levels, header, pad, balanced, out);
        }
    }
}
} // namespace

MapTree MapTree::fromVariant(const QVariantMap &root)
{
    MapTree t;
    addNode(t, root, -1, 0);
    return t;
}

QList<int> MapTree::pathTo(int node) const
{
    QList<int> p;
    for (int n = node; n >= 0 && n < nodes.size(); n = nodes.at(n).parent) {
        p.prepend(n);
    }
    return p;
}

QList<double> mapShares(const QList<double> &values, bool balanced)
{
    QList<double> shares;
    double total = 0;
    for (double v : values) {
        const double w = v > 0 ? (balanced ? std::sqrt(v) : v) : 0;
        shares.append(w);
        total += w;
    }
    if (total <= 0) {
        return shares;
    }
    for (double &s : shares) {
        s /= total;
    }
    if (!balanced || shares.size() < 3) {
        return shares;
    }
    // Whatever is over the limit is handed to the others in proportion, which can push another one over: repeat.
    QList<bool> held(shares.size(), false);
    for (;;) {
        double excess = 0, free = 0;
        for (qsizetype i = 0; i < shares.size(); ++i) {
            if (!held[i] && shares[i] > MapLargestShare) {
                excess += shares[i] - MapLargestShare;
                shares[i] = MapLargestShare;
                held[i] = true;
            }
        }
        for (qsizetype i = 0; i < shares.size(); ++i) {
            free += held[i] ? 0 : shares[i];
        }
        if (excess <= 1e-12 || free <= 0) {
            return shares;
        }
        for (qsizetype i = 0; i < shares.size(); ++i) {
            if (!held[i]) {
                shares[i] += excess * shares[i] / free;
            }
        }
    }
}

QList<TreemapCell> treemapLayout(const MapTree &tree, int focus, const QRectF &area, int levels, double header,
                                 double pad, bool balanced)
{
    QList<TreemapCell> out;
    if (focus < 0 || focus >= tree.nodes.size() || area.isEmpty()) {
        return out;
    }
    layoutLevel(tree, focus, area, 0, levels, header, pad, balanced, out);
    return out;
}

QList<SunburstArc> sunburstLayout(const MapTree &tree, int focus, int levels, double minSpan, bool balanced)
{
    QList<SunburstArc> out;
    if (focus < 0 || focus >= tree.nodes.size()) {
        return out;
    }
    auto recurse = [&](auto &&self, int node, double start, double span, int level) -> void {
        if (level >= levels) {
            return;
        }
        const QList<int> &children = tree.nodes.at(node).children;
        QList<double> values;
        for (int c : children) {
            values.append(tree.nodes.at(c).value);
        }
        const QList<double> shares = mapShares(values, balanced);
        double a = start;
        for (qsizetype i = 0; i < children.size(); ++i) {
            const int c = children.at(i);
            const double s = span * shares.at(i);
            if (s >= minSpan && s > 0) {
                out.append({c, level, a, s});
                self(self, c, a, s, level + 1);
            }
            a += s;
        }
    };
    recurse(recurse, focus, 0.0, 2 * M_PI, 0);
    return out;
}
} // namespace Wrangler

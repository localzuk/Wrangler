// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/GraphLayout.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>

#include <cstring>
#include <graphviz/cgraph.h>
#include <graphviz/gvc.h>

namespace Wrangler
{
GraphLayoutResult layoutGraph(const QList<QSizeF> &nodeSizes, const QList<QPair<int, int>> &edges, bool leftToRight)
{
    static QMutex mutex;
    QMutexLocker lock(&mutex);

    GraphLayoutResult result;
    GVC_t *gvc = gvContext();
    if (!gvc) {
        result.error = QStringLiteral("Graphviz could not be initialised");
        return result;
    }
    Agraph_t *g = agopen(const_cast<char *>("deps"), Agdirected, nullptr);
    agattr(g, AGRAPH, const_cast<char *>("rankdir"), const_cast<char *>(leftToRight ? "LR" : "TB"));
    agattr(g, AGRAPH, const_cast<char *>("ranksep"), const_cast<char *>("0.5"));
    agattr(g, AGRAPH, const_cast<char *>("nodesep"), const_cast<char *>("0.15"));
    agattr(g, AGNODE, const_cast<char *>("shape"), const_cast<char *>("box"));
    agattr(g, AGNODE, const_cast<char *>("fixedsize"), const_cast<char *>("true"));
    agattr(g, AGNODE, const_cast<char *>("label"), const_cast<char *>(""));
    agattr(g, AGNODE, const_cast<char *>("width"), const_cast<char *>("1"));
    agattr(g, AGNODE, const_cast<char *>("height"), const_cast<char *>("1"));

    QList<Agnode_t *> nodes;
    for (qsizetype i = 0; i < nodeSizes.size(); ++i) {
        const QByteArray name = "n" + QByteArray::number(i);
        Agnode_t *n = agnode(g, const_cast<char *>(name.constData()), 1);
        agset(n, const_cast<char *>("width"), QByteArray::number(nodeSizes.at(i).width() / 72.0, 'f', 4).data());
        agset(n, const_cast<char *>("height"), QByteArray::number(nodeSizes.at(i).height() / 72.0, 'f', 4).data());
        nodes.append(n);
    }
    for (const auto &e : edges) {
        agedge(g, nodes.at(e.first), nodes.at(e.second), nullptr, 1);
    }

    char *data = nullptr;
    size_t len = 0;
    if (gvLayout(gvc, g, "dot") != 0 || gvRenderData(gvc, g, "plain", &data, &len) != 0 || !data) {
        result.error = QStringLiteral("Graphviz layout failed");
        agclose(g);
        gvFreeContext(gvc);
        return result;
    }
    const QByteArray plain(data, int(len));
    gvFreeRenderData(data);
    gvFreeLayout(gvc, g);
    agclose(g);
    gvFreeContext(gvc);

    // plain format: "graph scale w h" / "node name x y w h ..." / "edge tail head n x y ... style color"
    // Units are inches, origin bottom-left.
    result.nodeRects.resize(nodeSizes.size());
    QHash<QPair<int, int>, QList<QPointF>> splines;
    double height = 0;
    struct Raw {
        int idx;
        double x, y, w, h;
    };
    QList<Raw> rawNodes;
    struct RawEdge {
        int a, b;
        QList<QPointF> pts;
    };
    QList<RawEdge> rawEdges;
    for (const QByteArray &line : plain.split('\n')) {
        const QList<QByteArray> t = line.simplified().split(' ');
        if (t.isEmpty()) {
            continue;
        }
        if (t[0] == "graph" && t.size() >= 4) {
            result.size = QSizeF(t[2].toDouble() * 72.0, t[3].toDouble() * 72.0);
            height = result.size.height();
        } else if (t[0] == "node" && t.size() >= 6 && t[1].startsWith('n')) {
            rawNodes.append({t[1].mid(1).toInt(), t[2].toDouble() * 72.0, t[3].toDouble() * 72.0,
                             t[4].toDouble() * 72.0, t[5].toDouble() * 72.0});
        } else if (t[0] == "edge" && t.size() >= 5) {
            const int n = t[3].toInt();
            if (t.size() < 4 + 2 * n) {
                continue;
            }
            RawEdge re{t[1].mid(1).toInt(), t[2].mid(1).toInt(), {}};
            for (int i = 0; i < n; ++i) {
                re.pts.append(QPointF(t[4 + 2 * i].toDouble() * 72.0, t[5 + 2 * i].toDouble() * 72.0));
            }
            rawEdges.append(re);
        }
    }
    if (rawNodes.size() != nodeSizes.size()) {
        result.error = QStringLiteral("Graphviz returned an incomplete layout");
        return result;
    }
    for (const Raw &r : std::as_const(rawNodes)) {
        result.nodeRects[r.idx] = QRectF(r.x - r.w / 2, height - r.y - r.h / 2, r.w, r.h);
    }
    for (RawEdge &re : rawEdges) {
        for (QPointF &p : re.pts) {
            p.setY(height - p.y());
        }
        splines.insert({re.a, re.b}, re.pts);
    }
    for (const auto &e : edges) {
        result.edgePoints.append(splines.value(e));
    }
    result.ok = true;
    return result;
}
} // namespace Wrangler

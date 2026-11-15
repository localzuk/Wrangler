// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/PlanGraphModel.h"

#include "graph/GraphLayout.h"

#include <QFutureWatcher>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
constexpr int MaxNodes = 150;
}

void PlanGraphModel::setSpec(const QVariantMap &spec)
{
    m_spec = spec;
    Q_EMIT specChanged();
    const int gen = ++m_generation;
    const QVariantList nodes = spec.value(QStringLiteral("nodes")).toList();
    const QVariantList edges = spec.value(QStringLiteral("edges")).toList();
    m_nodes.clear();
    m_edges.clear();
    m_size = {};
    m_message.clear();
    m_useList = nodes.size() > MaxNodes;
    if (nodes.isEmpty() || m_useList) {
        if (m_useList) {
            m_message = tr("This install adds too many items to draw. Showing the list instead.");
        }
        Q_EMIT layoutChanged();
        return;
    }
    m_busy = true;
    Q_EMIT busyChanged();

    struct Out {
        GraphLayoutResult layout;
        QList<QPair<int, int>> edges;
        QList<bool> dashed; // aligned with `edges`: some input edges are dropped, so indexes shift
    };
    auto *w = new QFutureWatcher<Out>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, gen, nodes, edges] {
        const Out out = w->result();
        w->deleteLater();
        if (gen != m_generation) {
            return;
        }
        m_busy = false;
        if (!out.layout.ok) {
            m_useList = true;
            m_message = tr("The graph layout failed. Showing the list instead.");
        } else {
            m_size = out.layout.size;
            for (qsizetype i = 0; i < nodes.size(); ++i) {
                const QVariantMap n = nodes.at(i).toMap();
                const QRectF r = out.layout.nodeRects.at(i);
                const QString state = n.value(QStringLiteral("state")).toString();
                m_nodes.append(QVariantMap{
                    {QStringLiteral("key"), n.value(QStringLiteral("id"))},
                    {QStringLiteral("label"), n.value(QStringLiteral("label"))},
                    {QStringLiteral("sub"), n.value(QStringLiteral("sub"))},
                    {QStringLiteral("source"), n.value(QStringLiteral("source"), -1)},
                    {QStringLiteral("x"), r.x()},
                    {QStringLiteral("y"), r.y()},
                    {QStringLiteral("w"), r.width()},
                    {QStringLiteral("h"), r.height()},
                    {QStringLiteral("center"), state == QLatin1String("target")},
                    {QStringLiteral("added"), state == QLatin1String("new") || state == QLatin1String("target")},
                    {QStringLiteral("upgraded"), state == QLatin1String("upgrade")},
                    {QStringLiteral("more"), false},
                    {QStringLiteral("remove"), false}});
            }
            for (qsizetype i = 0; i < out.edges.size(); ++i) {
                QVariantList pts;
                for (const QPointF &p : out.layout.edgePoints.at(i)) {
                    pts.append(p);
                }
                m_edges.append(QVariantMap{
                    {QStringLiteral("points"), pts},
                    {QStringLiteral("dashed"), edges.at(i).toMap().value(QStringLiteral("dashed")).toBool()}});
            }
        }
        Q_EMIT layoutChanged();
        Q_EMIT busyChanged();
    });
    w->setFuture(QtConcurrent::run([nodes, edges] {
        Out out;
        QList<QSizeF> sizes;
        QHash<QString, int> index;
        for (qsizetype i = 0; i < nodes.size(); ++i) {
            const QVariantMap n = nodes.at(i).toMap();
            index.insert(n.value(QStringLiteral("id")).toString(), int(i));
            sizes.append(
                QSizeF(qBound(110, int(n.value(QStringLiteral("label")).toString().size()) * 8 + 28, 230), 48));
        }
        for (const QVariant &e : edges) {
            const QVariantMap m = e.toMap();
            const int a = index.value(m.value(QStringLiteral("from")).toString(), -1),
                      b = index.value(m.value(QStringLiteral("to")).toString(), -1);
            if (a >= 0 && b >= 0 && a != b) {
                out.edges.append({a, b});
                out.dashed.append(m.value(QStringLiteral("dashed")).toBool());
            }
        }
        out.layout = layoutGraph(sizes, out.edges, true);
        return out;
    }));
}
} // namespace Wrangler

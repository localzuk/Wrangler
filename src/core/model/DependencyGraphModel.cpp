// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/DependencyGraphModel.h"

#include "model/ItemListModel.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
QSizeF nodeSize(const SystemGraph &g, const EgoNode &n)
{
    if (n.node < 0) {
        return {110, 34};
    }
    const int chars = int(g.item(n.node).name.size());
    return {double(qBound(110, chars * 8 + 28, 230)), 48.0};
}

struct Computed {
    int generation = 0;
    EgoGraph ego;
    GraphLayoutResult layout;
    QList<QSizeF> sizes;
    std::shared_ptr<const SystemGraph> graph;
};
} // namespace

DependencyGraphModel::DependencyGraphModel(QObject *parent) : QObject(parent) {}

QObject *DependencyGraphModel::inventory() const
{
    return m_inventory;
}

void DependencyGraphModel::setInventory(QObject *inv)
{
    if (m_inventory == inv) {
        return;
    }
    if (m_inventory) {
        disconnect(m_inventory, nullptr, this, nullptr);
    }
    m_inventory = inv;
    if (auto *model = qobject_cast<ItemListModel *>(inv)) {
        connect(model, &ItemListModel::graphChanged, this, [this] {
            m_expanded.clear();
            refresh();
        });
    }
    Q_EMIT inventoryChanged();
    refresh();
}

void DependencyGraphModel::setRefKey(const QString &k)
{
    if (m_refKey != k) {
        m_refKey = k;
        m_expanded.clear();
        Q_EMIT refKeyChanged();
        refresh();
    }
}

void DependencyGraphModel::setDirection(int d)
{
    if (m_direction != d) {
        m_direction = d;
        m_expanded.clear();
        Q_EMIT directionChanged();
        refresh();
    }
}

void DependencyGraphModel::setDepth(int d)
{
    d = qBound(1, d, 4);
    if (m_depth != d) {
        m_depth = d;
        Q_EMIT depthChanged();
        refresh();
    }
}

void DependencyGraphModel::setIncludeOptional(bool v)
{
    if (m_includeOptional != v) {
        m_includeOptional = v;
        Q_EMIT includeOptionalChanged();
        refresh();
    }
}

void DependencyGraphModel::setHighlightKeys(const QStringList &keys)
{
    if (m_highlight != keys) {
        m_highlight = keys;
        Q_EMIT highlightKeysChanged();
        refresh();
    }
}

void DependencyGraphModel::expand(const QString &moreKey)
{
    m_expanded.insert(moreKey);
    refresh();
}

QVariantMap DependencyGraphModel::nodeData(const SystemGraph &g, const EgoNode &n, const QRectF &r, bool)
{
    QVariantMap m{{QStringLiteral("x"), r.x()},
                  {QStringLiteral("y"), r.y()},
                  {QStringLiteral("w"), r.width()},
                  {QStringLiteral("h"), r.height()}};
    if (n.node < 0) {
        m.insert(QStringLiteral("more"), true);
        m.insert(QStringLiteral("key"), QString(QStringLiteral("more:") + n.moreKey));
        m.insert(QStringLiteral("moreKey"), n.moreKey);
        m.insert(QStringLiteral("label"), QStringLiteral("+%1 more").arg(n.hiddenCount));
        m.insert(QStringLiteral("sub"), QString());
        m.insert(QStringLiteral("source"), -1);
        return m;
    }
    const Item &it = g.item(n.node);
    m.insert(QStringLiteral("more"), false);
    m.insert(QStringLiteral("key"), ItemListModel::refKey(it.ref));
    m.insert(QStringLiteral("label"), it.name);
    m.insert(QStringLiteral("sub"), it.version);
    m.insert(QStringLiteral("size"), it.installedSize);
    m.insert(QStringLiteral("source"), int(it.ref.source));
    m.insert(QStringLiteral("center"), n.center);
    m.insert(QStringLiteral("explicit"), it.explicitlyInstalled);
    m.insert(QStringLiteral("orphan"), g.isOrphan(n.node));
    return m;
}

void DependencyGraphModel::refresh()
{
    auto *model = qobject_cast<ItemListModel *>(m_inventory.data());
    const int gen = ++m_generation;
    if (!model || !model->graph() || m_refKey.isEmpty()) {
        m_nodes.clear();
        m_edges.clear();
        m_size = {};
        m_useList = false;
        m_message.clear();
        Q_EMIT layoutChanged();
        return;
    }
    const auto graph = model->graph();
    const int center = graph->indexOf(model->itemRef(m_refKey));
    if (center < 0) {
        return;
    }

    EgoOptions opt;
    opt.direction = static_cast<EgoOptions::Direction>(m_direction == 0   ? EgoOptions::Dependencies
                                                       : m_direction == 1 ? EgoOptions::Dependents
                                                                          : EgoOptions::Both);
    opt.depth = m_depth;
    opt.includeOptional = m_includeOptional;
    opt.expanded = m_expanded;
    const bool lr = true;

    m_busy = true;
    Q_EMIT busyChanged();

    auto *watcher = new QFutureWatcher<Computed>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, gen, lr] {
        const Computed c = watcher->result();
        watcher->deleteLater();
        if (gen != m_generation) {
            return; // a newer request superseded this one
        }
        m_busy = false;
        m_nodes.clear();
        m_edges.clear();
        m_size = {};
        m_message.clear();
        m_useList = c.ego.truncated || !c.layout.ok;
        if (c.ego.truncated) {
            m_message = tr("This item is connected to too many others to draw. Showing the list instead.");
        } else if (!c.layout.ok) {
            m_message = tr("The graph layout failed (%1). Showing the list instead.").arg(c.layout.error);
        }
        if (c.layout.ok) {
            m_size = c.layout.size;
            for (qsizetype i = 0; i < c.ego.nodes.size(); ++i) {
                QVariantMap nd = nodeData(*c.graph, c.ego.nodes.at(i), c.layout.nodeRects.at(i), lr);
                nd.insert(QStringLiteral("remove"), m_highlight.contains(nd.value(QStringLiteral("key")).toString()));
                m_nodes.append(nd);
            }
            for (qsizetype i = 0; i < c.ego.edges.size(); ++i) {
                const EgoEdge &e = c.ego.edges.at(i);
                QVariantList pts;
                for (const QPointF &p : c.layout.edgePoints.at(i)) {
                    pts.append(p);
                }
                m_edges.append(QVariantMap{{QStringLiteral("points"), pts},
                                           {QStringLiteral("dashed"), e.type == EdgeType::OptDepends},
                                           {QStringLiteral("label"), e.label}});
            }
        }
        Q_EMIT layoutChanged();
        Q_EMIT busyChanged();
    });
    watcher->setFuture(QtConcurrent::run([graph = model->graph(), center, opt, lr, gen] {
        Computed c;
        c.generation = gen;
        c.graph = graph;
        c.ego = buildEgoGraph(*graph, center, opt);
        for (const EgoNode &n : std::as_const(c.ego.nodes)) {
            c.sizes.append(nodeSize(*graph, n));
        }
        if (!c.ego.truncated) {
            QList<QPair<int, int>> edges;
            for (const EgoEdge &e : std::as_const(c.ego.edges)) {
                edges.append({e.from, e.to});
            }
            c.layout = layoutGraph(c.sizes, edges, lr);
        }
        return c;
    }));
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"
#include "graph/EgoGraph.h"
#include "graph/GraphLayout.h"
#include "graph/SystemGraph.h"
#include "model/DependencyGraphModel.h"
#include "model/ItemListModel.h"

#include <QSignalSpy>
#include <QtTest>

using namespace Wrangler;

namespace
{
Item node(int i, bool expl, qint64 size)
{
    Item it;
    it.ref = {Source::Native, QString::number(i)};
    it.name = it.ref.id;
    it.installedSize = size;
    it.explicitlyInstalled = expl;
    return it;
}
} // namespace

class GraphViewTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void layoutPlacesNodesWithoutOverlapAndRoutesEdges()
    {
        const QList<QSizeF> sizes(5, QSizeF(100, 48));
        const QList<QPair<int, int>> edges{{0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 4}};
        const GraphLayoutResult r = layoutGraph(sizes, edges, true);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.nodeRects.size(), 5);
        QCOMPARE(r.edgePoints.size(), 5);
        for (int i = 0; i < 5; ++i) {
            QVERIFY(r.nodeRects[i].width() > 90);
            for (int j = i + 1; j < 5; ++j) {
                QVERIFY2(!r.nodeRects[i].intersects(r.nodeRects[j]), "nodes overlap");
            }
        }
        for (int e = 0; e < edges.size(); ++e) {
            const auto &pts = r.edgePoints[e];
            QVERIFY(pts.size() >= 4 && (pts.size() - 1) % 3 == 0); // cubic Bezier
            // Left-to-right: edges leave to the right of the tail and arrive left of the head.
            QVERIFY(pts.first().x() >= r.nodeRects[edges[e].first].center().x());
            QVERIFY(pts.last().x() <= r.nodeRects[edges[e].second].center().x());
        }
        QVERIFY(r.nodeRects[0].center().x() < r.nodeRects[4].center().x());
    }

    void layoutOfEmptyGraphFails_gracefully()
    {
        const GraphLayoutResult r = layoutGraph({}, {}, true);
        Q_UNUSED(r) // must not crash; ok or not is up to Graphviz
    }

    void egoGraphCollapsesHighFanOut()
    {
        Inventory inv;
        inv.items.append(node(0, true, 1000));
        for (int i = 1; i <= 25; ++i) {
            inv.items.append(node(i, false, 100 * i));
            inv.edges.append({inv.items[0].ref, inv.items[i].ref, EdgeType::Depends, {}});
        }
        const SystemGraph g = SystemGraph::build(inv);

        EgoOptions opt;
        opt.direction = EgoOptions::Dependencies;
        opt.depth = 1;
        opt.fanout = 10;
        EgoGraph ego = buildEgoGraph(g, 0, opt);
        // centre + 10 shown + one placeholder
        QCOMPARE(ego.nodes.size(), 12);
        const EgoNode &more = ego.nodes.last();
        QCOMPARE(more.node, -1);
        QCOMPARE(more.hiddenCount, 15);
        // the biggest neighbours are the ones shown
        QCOMPARE(g.item(ego.nodes.at(1).node).name, QStringLiteral("25"));

        opt.expanded.insert(more.moreKey);
        ego = buildEgoGraph(g, 0, opt);
        QCOMPARE(ego.nodes.size(), 26); // centre + all 25, no placeholder
        QVERIFY(!ego.truncated);
    }

    void dependencyModelLaysOutTheFixtureGraph()
    {
        FakeBackend backend;
        ItemListModel inventory;
        inventory.setBackend(&backend);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        QVERIFY(loaded.count() > 0 || loaded.wait(2000));

        DependencyGraphModel model;
        model.setInventory(&inventory);
        QSignalSpy laid(&model, &DependencyGraphModel::layoutChanged);
        model.setRefKey(ItemListModel::refKey({Source::Native, QStringLiteral("krita")}));
        QVERIFY(laid.wait(5000) || !model.busy());
        QTRY_VERIFY_WITH_TIMEOUT(!model.busy(), 5000);

        // krita needs qt6-base (python-numpy is optional and off by default).
        QCOMPARE(model.nodes().size(), 2);
        QCOMPARE(model.edges().size(), 1);
        QVERIFY(!model.useList());
        QVERIFY(model.contentWidth() > 0 && model.contentHeight() > 0);
        const QVariantMap centre = model.nodes().at(0).toMap().value(QStringLiteral("center")).toBool()
                                       ? model.nodes().at(0).toMap()
                                       : model.nodes().at(1).toMap();
        QCOMPARE(centre.value(QStringLiteral("label")).toString(), QStringLiteral("krita"));

        model.setIncludeOptional(true);
        QTRY_COMPARE_WITH_TIMEOUT(model.nodes().size(), 3, 5000);
        model.setDirection(2); // both: nothing needs krita, same graph
        QTRY_VERIFY_WITH_TIMEOUT(!model.busy() && model.nodes().size() == 3, 5000);
    }

    void egoGraphShowsBothDirectionsAndDepth()
    {
        Inventory inv;
        for (int i = 0; i < 5; ++i) {
            inv.items.append(node(i, i == 0, 10));
        }
        auto dep = [&](int a, int b, EdgeType t = EdgeType::Depends) {
            inv.edges.append({inv.items[a].ref, inv.items[b].ref, t, {}});
        };
        dep(0, 1); // 0 -> 1 -> 2 -> 3
        dep(1, 2);
        dep(2, 3);
        dep(1, 4, EdgeType::OptDepends);
        const SystemGraph g = SystemGraph::build(inv);

        EgoOptions opt;
        opt.direction = EgoOptions::Both;
        opt.depth = 1;
        EgoGraph ego = buildEgoGraph(g, 1, opt); // centre 1: needs 2 (and optionally 4); needed by 0
        QCOMPARE(ego.nodes.size(), 4);

        opt.includeOptional = false;
        QCOMPARE(buildEgoGraph(g, 1, opt).nodes.size(), 3);

        opt.depth = 2;
        QCOMPARE(buildEgoGraph(g, 1, opt).nodes.size(), 4); // 0, 1, 2, 3 (optional 4 excluded)

        opt.maxNodes = 2;
        QVERIFY(buildEgoGraph(g, 1, opt).truncated);
    }
};

QTEST_GUILESS_MAIN(GraphViewTest)
#include "tst_graphview.moc"

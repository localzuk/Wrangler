// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graph/MapLayout.h"

#include <QtTest>

using namespace Wrangler;

namespace
{
QVariantMap leaf(const char *name, double v)
{
    return {{QStringLiteral("name"), QString::fromLatin1(name)},
            {QStringLiteral("value"), v},
            {QStringLiteral("key"), QString::fromLatin1(name)}};
}
QVariantMap group(const char *name, const QVariantList &kids)
{
    double sum = 0;
    for (const QVariant &k : kids) {
        sum += k.toMap().value(QStringLiteral("value")).toDouble();
    }
    return {{QStringLiteral("name"), QString::fromLatin1(name)},
            {QStringLiteral("value"), sum},
            {QStringLiteral("children"), kids}};
}
MapTree sample()
{
    return MapTree::fromVariant(
        group("root", {group("a", {leaf("a1", 50), leaf("a2", 30), leaf("a3", 10)}),
                       group("b", {leaf("b1", 60), leaf("b2", 40)}), group("c", {leaf("c1", 10)})}));
}
} // namespace

class MapLayoutTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void treeIsSortedAndSums()
    {
        const MapTree t = sample();
        QCOMPARE(t.nodes.first().children.size(), 3);
        QCOMPARE(t.nodes[t.nodes.first().children.first()].name, QStringLiteral("b")); // 100 > 90 > 10
        QCOMPARE(t.nodes.first().value, 200.0);
        QCOMPARE(t.pathTo(t.nodes.first().children.first()).size(), 2);
    }

    void treemapAreasAreProportionalAndInsideTheCanvas()
    {
        const MapTree t = sample();
        const QRectF area(0, 0, 400, 300);
        const auto cells = treemapLayout(t, 0, area, 1);
        QCOMPARE(cells.size(), 3);
        double sum = 0;
        for (const TreemapCell &c : cells) {
            QVERIFY(area.contains(c.rect.adjusted(0.01, 0.01, -0.01, -0.01)));
            const double expected = t.nodes[c.node].value / 200.0 * area.width() * area.height();
            QVERIFY2(qAbs(c.rect.width() * c.rect.height() - expected) < 1.0, "area not proportional");
            sum += c.rect.width() * c.rect.height();
        }
        QVERIFY(qAbs(sum - area.width() * area.height()) < 1.0);
        for (int i = 0; i < cells.size(); ++i) {
            for (int j = i + 1; j < cells.size(); ++j) {
                QVERIFY(!cells[i]
                             .rect.adjusted(0.1, 0.1, -0.1, -0.1)
                             .intersects(cells[j].rect.adjusted(0.1, 0.1, -0.1, -0.1)));
            }
        }
    }

    void nestedLevelsStayInsideTheirParent()
    {
        const MapTree t = sample();
        const auto cells = treemapLayout(t, 0, QRectF(0, 0, 600, 400), 2);
        QHash<int, QRectF> rects;
        for (const TreemapCell &c : cells) {
            rects.insert(c.node, c.rect);
        }
        int nested = 0;
        for (const TreemapCell &c : cells) {
            if (c.level == 1) {
                ++nested;
                QVERIFY(rects[t.nodes[c.node].parent].contains(c.rect.adjusted(0.01, 0.01, -0.01, -0.01)));
            }
        }
        QVERIFY(nested >= 5);
    }

    void balancedSharesStopOneBlockTakingOver()
    {
        // Games, containers and the rest, in GiB: to scale the first is nearly everything.
        const QList<double> sizes{1690, 38, 27, 21, 3, 2, 1, 0.3};
        QVERIFY(mapShares(sizes, false).first() > 0.9);
        const QList<double> s = mapShares(sizes, true);
        double sum = 0;
        for (int i = 0; i < s.size(); ++i) {
            sum += s[i];
            QVERIFY(s[i] <= MapLargestShare + 1e-9);
            QVERIFY(i == 0 || s[i] <= s[i - 1] + 1e-9); // bigger is never drawn smaller
        }
        QVERIFY(qAbs(sum - 1) < 1e-9);
        QCOMPARE(s.first(), MapLargestShare);
        QVERIFY(s[1] > 0.1);
        // Two huge ones: handing out the first one's excess must not push the second over.
        for (double v : mapShares({1000, 900, 1}, true)) {
            QVERIFY(v <= MapLargestShare + 1e-9);
        }
        // With only two, or one, there is no limit to apply; equal sizes stay equal.
        QVERIFY(mapShares({100, 1}, true).first() > MapLargestShare);
        QCOMPARE(mapShares({5}, true).first(), 1.0);
        QCOMPARE(mapShares({2, 2, 2, 2}, true), (QList<double>{0.25, 0.25, 0.25, 0.25}));
    }

    void balancedMapsStillFillTheCanvas()
    {
        const MapTree t =
            MapTree::fromVariant(group("root", {leaf("games", 1000000), leaf("a", 100), leaf("b", 50), leaf("c", 10)}));
        const QRectF area(0, 0, 400, 300);
        double sum = 0, biggest = 0;
        for (const TreemapCell &c : treemapLayout(t, 0, area, 1, 16, 2, true)) {
            const double a = c.rect.width() * c.rect.height();
            sum += a;
            biggest = qMax(biggest, a);
        }
        QVERIFY(qAbs(sum - 120000) < 1.0);
        QVERIFY(qAbs(biggest - 120000 * MapLargestShare) < 1.0);
        double spans = 0;
        for (const SunburstArc &a : sunburstLayout(t, 0, 1, 0.004, true)) {
            spans += a.span;
            QVERIFY(a.span <= 2 * M_PI * MapLargestShare + 1e-9);
        }
        QVERIFY(qAbs(spans - 2 * M_PI) < 1e-6);
    }

    void sunburstSpansAddUpPerRing()
    {
        const MapTree t = sample();
        const auto arcs = sunburstLayout(t, 0, 2);
        double ring0 = 0;
        for (const SunburstArc &a : arcs) {
            if (a.level == 0) {
                ring0 += a.span;
            }
        }
        QVERIFY(qAbs(ring0 - 2 * M_PI) < 1e-9);
        // children never leave the parent's angular range
        for (const SunburstArc &a : arcs) {
            if (a.level == 1) {
                for (const SunburstArc &p : arcs) {
                    if (p.node == t.nodes[a.node].parent) {
                        QVERIFY(a.start >= p.start - 1e-9 && a.start + a.span <= p.start + p.span + 1e-9);
                    }
                }
            }
        }
    }

    void focusZoomsIntoASubtree()
    {
        const MapTree t = sample();
        const int b = t.nodes.first().children.first();
        const auto cells = treemapLayout(t, b, QRectF(0, 0, 100, 100), 1);
        QCOMPARE(cells.size(), 2);
        for (const TreemapCell &c : cells) {
            QCOMPARE(t.nodes[c.node].parent, b);
        }
    }
};

QTEST_GUILESS_MAIN(MapLayoutTest)
#include "tst_maplayout.moc"

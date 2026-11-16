// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/alpm/AlpmBackend.h"
#include "graph/AppEntities.h"
#include "graph/SystemGraph.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QRandomGenerator>
#include <QSet>
#include <QtTest>

using namespace Wrangler;

namespace
{
Item node(int i, bool expl, qint64 size = 10)
{
    Item it;
    it.ref = {Source::Native, QString::number(i)};
    it.name = it.ref.id;
    it.installedSize = size;
    it.explicitlyInstalled = expl;
    return it;
}

QSet<int> reachableWithout(const QList<QList<int>> &out, int root, int removed)
{
    QSet<int> seen;
    if (root == removed) {
        return seen;
    }
    QList<int> stack{root};
    seen.insert(root);
    while (!stack.isEmpty()) {
        const int v = stack.takeLast();
        for (int w : out.at(v)) {
            if (w != removed && !seen.contains(w)) {
                seen.insert(w);
                stack.append(w);
            }
        }
    }
    return seen;
}
} // namespace

class SystemGraphTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void dominatorsMatchBruteForceOnRandomGraphs()
    {
        QRandomGenerator rng(12345);
        for (int round = 0; round < 150; ++round) {
            const int n = 5 + int(rng.bounded(40));
            Inventory inv;
            for (int i = 0; i < n; ++i) {
                inv.items.append(node(i, rng.bounded(5) == 0, 1 + qint64(rng.bounded(100))));
            }
            const int edges = n + int(rng.bounded(3 * n));
            QList<QList<int>> hard(n + 1), out(n + 1);
            for (int e = 0; e < edges; ++e) {
                const int a = int(rng.bounded(n)), b = int(rng.bounded(n));
                const bool opt = rng.bounded(4) == 0;
                inv.edges.append(
                    {inv.items[a].ref, inv.items[b].ref, opt ? EdgeType::OptDepends : EdgeType::Depends, {}});
                if (a != b && !opt) { // optional edges never keep anything installed
                    out[a].append(b);
                    hard[a].append(b);
                }
            }
            const SystemGraph g = SystemGraph::build(inv);

            // Model: ROOT -> explicit items; hard edges decide orphans; the dominator graph (hard + optional)
            // additionally has ROOT -> every orphan nothing requires, because those are still installed.
            for (int i = 0; i < n; ++i) {
                if (inv.items.at(i).explicitlyInstalled) {
                    hard[n].append(i);
                }
            }
            const QSet<int> hardReach = reachableWithout(hard, n, -1);
            for (int i = 0; i < n; ++i) {
                bool required = false;
                for (int a = 0; a < n; ++a) {
                    required = required || hard[a].contains(i);
                }
                if (inv.items.at(i).explicitlyInstalled || (!hardReach.contains(i) && !required)) {
                    out[n].append(i);
                }
            }
            const QSet<int> all = reachableWithout(out, n, -1);
            for (int d = 0; d < n; ++d) {
                // d dominates v iff removing d makes v unreachable (and v was reachable).
                const QSet<int> without = reachableWithout(out, n, d);
                QSet<int> expected;
                for (int v : all) {
                    if (v != n && !without.contains(v)) {
                        expected.insert(v);
                    }
                }
                const QList<int> got = g.dominated(d);
                QCOMPARE(QSet<int>(got.begin(), got.end()), expected);
                {
                    qint64 size = 0;
                    for (int v : expected) {
                        size += inv.items.at(v).installedSize;
                    }
                    QCOMPARE(g.exclusiveSize(d), size);
                    QCOMPARE(g.exclusiveCount(d), int(expected.size()));
                }
            }
            for (int v = 0; v < n; ++v) {
                QCOMPARE(g.isOrphan(v), !hardReach.contains(v));
            }
        }
    }

    void footprintSharedVersusExclusive()
    {
        // ROOT -> a, b (explicit).  a -> x, s.  b -> y, s.  s -> t.
        Inventory inv;
        for (int i = 0; i < 6; ++i) {
            inv.items.append(node(i, i < 2, 100));
        }
        auto dep = [&](int a, int b) { inv.edges.append({inv.items[a].ref, inv.items[b].ref, EdgeType::Depends, {}}); };
        dep(0, 2); // a -> x
        dep(0, 4); // a -> s
        dep(1, 3); // b -> y
        dep(1, 4); // b -> s
        dep(4, 5); // s -> t
        const SystemGraph g = SystemGraph::build(inv);
        const auto f = g.footprint(0);
        QCOMPARE(f.exclusiveCount, 2); // a and x; s is shared
        QCOMPARE(f.exclusiveSize, qint64(200));
        QCOMPARE(f.reachableCount, 3); // x, s, t
        QCOMPARE(f.sharedCount, 2);    // s, t
        QCOMPARE(g.idom(4), -1);       // only ROOT dominates s
    }

    void whyChainsAreShortestAndStartAtExplicitItems()
    {
        Inventory inv;
        for (int i = 0; i < 5; ++i) {
            inv.items.append(node(i, i == 0, 10));
        }
        auto dep = [&](int a, int b) { inv.edges.append({inv.items[a].ref, inv.items[b].ref, EdgeType::Depends, {}}); };
        dep(0, 1);
        dep(1, 2);
        dep(2, 3);
        dep(0, 3); // shortcut
        const SystemGraph g = SystemGraph::build(inv);
        const auto chains = g.whyChains(3);
        QCOMPARE(chains.size(), 1);
        QCOMPARE(chains.first(), (QList<int>{0, 3}));
        QCOMPARE(g.whyChains(0).first(), (QList<int>{0}));
        QVERIFY(g.whyChains(4).isEmpty()); // orphan
        QVERIFY(g.isOrphan(4));
    }

    void optionalDependenciesDoNotKeepThingsAlive()
    {
        Inventory inv;
        inv.items = {node(0, true), node(1, false)};
        inv.edges.append({inv.items[0].ref, inv.items[1].ref, EdgeType::OptDepends, {}});
        const SystemGraph g = SystemGraph::build(inv);
        QVERIFY(g.isOrphan(1));
        QVERIFY(g.keptByOptionalOnly(1));
    }

    void appEntitiesGroupAcrossSources()
    {
        QList<Item> items;
        auto app = [&](Source s, const char *id, const char *name, const char *asId) {
            Item i;
            i.ref = {s, QString::fromLatin1(id)};
            i.name = QString::fromLatin1(name);
            i.appstreamId = QString::fromLatin1(asId);
            i.kind = Kind::Application;
            items << i;
        };
        app(Source::Native, "krita", "krita", "org.kde.krita");
        app(Source::Flatpak, "app/org.kde.krita/x86_64/stable@system", "Krita", "org.kde.krita");
        app(Source::Snap, "krita", "Krita", "");
        app(Source::Native, "kate", "kate", "org.kde.kate");
        const auto dupes = crossSourceDuplicates(items);
        QCOMPARE(dupes.size(), 1);
        QCOMPARE(dupes.first().members.size(), 3);
    }

    // Phase 2 acceptance: footprints agree with `pacman -Rsp` on 20 sampled packages.
    void footprintMatchesPacmanRsDryRun()
    {
        if (QProcess::execute(QStringLiteral("pacman"), {QStringLiteral("--version")}) != 0 ||
            !QFile::exists(QStringLiteral("/var/lib/pacman/local"))) {
            QSKIP("pacman not available");
        }
        AlpmBackend backend(QStringLiteral("/"), QStringLiteral("/var/lib/pacman"), QString());
        const Inventory inv = backend.readInventory();

        QElapsedTimer timer;
        timer.start();
        SystemGraph g = SystemGraph::build(inv);
        qInfo("graph build: %lld ms for %d nodes", timer.elapsed(), int(g.nodeCount()));
        if (qEnvironmentVariableIsSet("WRANGLER_STRICT_BENCH")) {
            QVERIFY2(timer.elapsed() < 500, "graph build too slow");
        }
        timer.restart();
        g.rebuildDominators();
        qInfo("dominator rebuild: %lld ms", timer.elapsed());
        if (qEnvironmentVariableIsSet("WRANGLER_STRICT_BENCH")) {
            // Phase 2 targets on the reference machine: full graph under 500 ms, dominator rebuild under 50 ms.
            QVERIFY2(timer.elapsed() < 50, "dominator rebuild too slow");
        }

        QList<int> explicitNodes;
        for (int i = 0; i < g.nodeCount(); ++i) {
            if (g.item(i).explicitlyInstalled && g.item(i).ref.source == Source::Native) {
                explicitNodes.append(i);
            }
        }
        QVERIFY(explicitNodes.size() >= 20);

        // Sample evenly across the explicit packages; pacman refuses to remove ones other packages
        // require, so keep walking until 20 comparable packages have been checked.
        int checked = 0, mismatches = 0;
        const int step = int(explicitNodes.size()) / 40;
        for (int k = 0; k < explicitNodes.size() && checked < 20; ++k) {
            const int node = explicitNodes.at((k * qMax(1, step)) % int(explicitNodes.size()));
            const QString name = g.item(node).name;
            QProcess p;
            p.start(QStringLiteral("pacman"),
                    {QStringLiteral("-Rsp"), QStringLiteral("--print-format"), QStringLiteral("%n"), name});
            QVERIFY(p.waitForFinished(30000));
            if (p.exitCode() != 0) {
                continue; // pacman refuses to remove it (something else requires it): nothing to compare
            }
            QSet<QString> expected;
            for (const QByteArray &line : p.readAllStandardOutput().split('\n')) {
                if (!line.trimmed().isEmpty()) {
                    expected.insert(QString::fromUtf8(line.trimmed()));
                }
            }
            if (expected.isEmpty()) {
                continue; // pacman refused (e.g. required by another package): nothing to compare
            }
            QSet<QString> got;
            for (int v : g.dominated(node)) {
                got.insert(g.item(v).name);
            }
            ++checked;
            if (got != expected) {
                ++mismatches;
                QSet<QString> onlyOurs = got - expected, onlyPacman = expected - got;
                qWarning("%s: ours-only=%s pacman-only=%s", qPrintable(name),
                         qPrintable(QStringList(onlyOurs.begin(), onlyOurs.end()).join(QLatin1Char(','))),
                         qPrintable(QStringList(onlyPacman.begin(), onlyPacman.end()).join(QLatin1Char(','))));
            }
        }
        qInfo("compared %d packages with pacman -Rsp, %d mismatches", checked, mismatches);
        // A minimal system (a CI container) may have fewer than 20 packages pacman is willing to remove.
        if (checked == 0) {
            QSKIP("no explicitly installed package that pacman would remove");
        }
        QCOMPARE(mismatches, 0);
    }

    void orphansIncludePacmanQdt()
    {
        if (!QFile::exists(QStringLiteral("/var/lib/pacman/local"))) {
            QSKIP("no pacman database");
        }
        AlpmBackend backend(QStringLiteral("/"), QStringLiteral("/var/lib/pacman"), QString());
        const SystemGraph g = SystemGraph::build(backend.readInventory());
        QProcess p;
        p.start(QStringLiteral("pacman"), {QStringLiteral("-Qdtq")});
        QVERIFY(p.waitForFinished(30000));
        QSet<QString> ours;
        for (int v : g.orphans()) {
            if (g.item(v).ref.source == Source::Native) {
                ours.insert(g.item(v).name);
            }
        }
        for (const QByteArray &line : p.readAllStandardOutput().split('\n')) {
            if (!line.trimmed().isEmpty()) {
                QVERIFY2(ours.contains(QString::fromUtf8(line.trimmed())), line.constData());
            }
        }
    }
};

QTEST_GUILESS_MAIN(SystemGraphTest)
#include "tst_systemgraph.moc"

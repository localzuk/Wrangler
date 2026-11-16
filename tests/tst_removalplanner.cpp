// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"
#include "backends/alpm/AlpmBackend.h"
#include "graph/RemovalPlanner.h"
#include "graph/SystemGraph.h"

#include <QProcess>
#include <QRandomGenerator>
#include <QSet>
#include <QStandardPaths>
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
} // namespace

class RemovalPlannerTest : public QObject
{
    Q_OBJECT
  private:
    // The cleanup page's default orphan selection for the database at root/dbPath must be exactly
    // `pacman -Qdt`, and removing it all must match `pacman -Rsp`. Returns whether there were any orphans;
    // `removed` gets the names the plan would remove. Failures are recorded with QVERIFY.
    static bool compareOrphansWithPacman(const QString &root, const QString &dbPath, const QString &conf,
                                         QStringList *removed)
    {
        AlpmBackend backend(root, dbPath, QString());
        const SystemGraph g = SystemGraph::build(backend.readInventory());
        QSet<QString> ours;
        QList<int> heads;
        for (int n = 0; n < g.nodeCount(); ++n) {
            const Source src = g.item(n).ref.source;
            if ((src != Source::Native && src != Source::Aur) || !g.isOrphan(n) || !g.hardIn(n).isEmpty()) {
                continue;
            }
            bool optionalUse = false;
            for (const auto &l : g.dependents(n)) {
                optionalUse = optionalUse || l.type == EdgeType::OptDepends;
            }
            if (!optionalUse) {
                ours.insert(g.item(n).name);
                heads << n;
            }
        }
        const QStringList where{QStringLiteral("--root"),   root, QStringLiteral("--dbpath"), dbPath,
                                QStringLiteral("--config"), conf};
        auto lines = [](QProcess &p) {
            QSet<QString> out;
            for (const QByteArray &l : p.readAllStandardOutput().split('\n')) {
                if (!l.trimmed().isEmpty()) {
                    out.insert(QString::fromUtf8(l.trimmed()));
                }
            }
            return out;
        };
        QProcess p;
        p.start(QStringLiteral("pacman"), where + QStringList{QStringLiteral("-Qdtq")});
        [&] { QVERIFY(p.waitForFinished(30000)); }();
        const QSet<QString> pacman = lines(p);
        [&] {
            QVERIFY2(ours == pacman,
                     qPrintable(QStringList((ours - pacman).values()).join(QLatin1Char(',')) + QStringLiteral(" | ") +
                                QStringList((pacman - ours).values()).join(QLatin1Char(','))));
        }();
        if (heads.isEmpty() || QTest::currentTestFailed()) {
            return !heads.isEmpty();
        }

        const RemovalPreview all = planRemoval(g, heads, true, false);
        QStringList args =
            where + QStringList{QStringLiteral("-Rsp"), QStringLiteral("--print-format"), QStringLiteral("%n")};
        for (int h : heads) {
            args << g.item(h).name;
        }
        QProcess rs;
        rs.start(QStringLiteral("pacman"), args);
        QSet<QString> got;
        for (int v : all.toRemove) {
            got.insert(g.item(v).name);
        }
        [&] {
            QVERIFY(!all.blocked());
            QVERIFY(rs.waitForFinished(30000));
            QVERIFY2(rs.exitCode() == 0, rs.readAllStandardError().constData());
            const QSet<QString> expected = lines(rs);
            QVERIFY2(got == expected,
                     qPrintable(QStringList((got - expected).values()).join(QLatin1Char(',')) + QStringLiteral(" | ") +
                                QStringList((expected - got).values()).join(QLatin1Char(','))));
        }();
        *removed = got.values();
        return true;
    }

  private Q_SLOTS:
    void removingOnlyTheTargetLeavesItsDependencies()
    {
        // a(explicit) -> x ; a -> s ; b(explicit) -> s
        Inventory inv;
        for (int i = 0; i < 4; ++i) {
            inv.items.append(node(i, i < 2, 100));
        }
        auto dep = [&](int a, int b) { inv.edges.append({inv.items[a].ref, inv.items[b].ref, EdgeType::Depends, {}}); };
        dep(0, 2);
        dep(0, 3);
        dep(1, 3);
        const SystemGraph g = SystemGraph::build(inv);

        RemovalPreview only = planRemoval(g, {0}, false, false);
        QCOMPARE(only.toRemove, (QList<int>{0}));
        QCOMPARE(only.freedSize, qint64(100));
        QVERIFY(!only.blocked());

        RemovalPreview deep = planRemoval(g, {0}, true, false);
        QCOMPARE(QSet<int>(deep.toRemove.begin(), deep.toRemove.end()), (QSet<int>{0, 2})); // s stays: b needs it
        QCOMPARE(deep.freedSize, qint64(200));
        QCOMPARE(deep.keptShared, (QList<int>{3}));
    }

    void removingSomethingStillNeededIsBlocked()
    {
        Inventory inv;
        for (int i = 0; i < 3; ++i) {
            inv.items.append(node(i, i == 0, 10));
        }
        inv.edges.append({inv.items[0].ref, inv.items[1].ref, EdgeType::Depends, {}});
        inv.edges.append({inv.items[1].ref, inv.items[2].ref, EdgeType::OptDepends, {}});
        const SystemGraph g = SystemGraph::build(inv);

        const RemovalPreview p = planRemoval(g, {1}, false, false); // 0 needs 1
        QVERIFY(p.blocked());
        QCOMPARE(p.blockedBy, (QList<int>{0}));
        QCOMPARE(p.blockedNeeds, (QList<int>{1}));
        // Optional dependencies never block removal.
        QVERIFY(!planRemoval(g, {2}, false, false).blocked());
    }

    void removingAChainOfOrphansTogetherIsNotBlocked()
    {
        // orphan o1 -> o2 (nothing chosen needs either)
        Inventory inv;
        inv.items = {node(0, true), node(1, false), node(2, false)};
        inv.edges.append({inv.items[1].ref, inv.items[2].ref, EdgeType::Depends, {}});
        const SystemGraph g = SystemGraph::build(inv);
        QVERIFY(planRemoval(g, {1}, false, false).blockedBy.isEmpty()); // o1 has no requirers
        QVERIFY(planRemoval(g, {2}, false, false).blocked());           // o1 still needs o2
        const RemovalPreview both = planRemoval(g, {1}, true, false);
        QCOMPARE(QSet<int>(both.toRemove.begin(), both.toRemove.end()), (QSet<int>{1, 2}));
    }

    void singleTargetMatchesTheDominatorSetOnRandomGraphs()
    {
        QRandomGenerator rng(777);
        for (int round = 0; round < 100; ++round) {
            const int n = 6 + int(rng.bounded(30));
            Inventory inv;
            for (int i = 0; i < n; ++i) {
                inv.items.append(node(i, rng.bounded(5) == 0, 1 + qint64(rng.bounded(50))));
            }
            for (int e = 0; e < 2 * n; ++e) {
                const int a = int(rng.bounded(n)), b = int(rng.bounded(n));
                inv.edges.append({inv.items[a].ref, inv.items[b].ref, EdgeType::Depends, {}});
            }
            const SystemGraph g = SystemGraph::build(inv);
            for (int t = 0; t < n; ++t) {
                const RemovalPreview p = planRemoval(g, {t}, true, false);
                const QList<int> dom = g.dominated(t);
                if (dom.isEmpty()) {
                    continue; // member of an orphan cycle: not in the dominator tree
                }
                QCOMPARE(QSet<int>(p.toRemove.begin(), p.toRemove.end()), QSet<int>(dom.begin(), dom.end()));
                QCOMPARE(p.freedSize, g.exclusiveSize(t));
            }
        }
    }

    // Phase 4 acceptance: the orphans the cleanup page ticks by default are exactly `pacman -Qdt`, and removing them
    // together is not blocked and frees only what `pacman -Rs` on them would. Checked on a scratch root with known
    // orphans (always), and on this machine's own database when it has one.
    void defaultOrphanSelectionMatchesPacmanQdt()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("pacman")).isEmpty()) {
            QSKIP("pacman is not installed");
        }
        ScratchRoot s;
        using P = ScratchRoot::Pkg;
        auto dep = [](const QString &name, const QStringList &depends = {}) {
            P p;
            p.name = name;
            p.depends = depends;
            p.explicitReason = false;
            return p;
        };
        P app;
        app.name = QStringLiteral("app");
        app.depends = {QStringLiteral("liba")};
        // top and lone are orphans; leaf goes with top; liba stays, because app still needs it.
        QVERIFY(s.install({app, dep(QStringLiteral("liba")),
                           dep(QStringLiteral("top"), {QStringLiteral("leaf"), QStringLiteral("liba")}),
                           dep(QStringLiteral("leaf")), dep(QStringLiteral("lone"))}));
        QStringList removed;
        QVERIFY(compareOrphansWithPacman(s.ctx.root, s.ctx.dbPath, s.ctx.confFile, &removed));
        removed.sort();
        QCOMPARE(removed, (QStringList{QStringLiteral("leaf"), QStringLiteral("lone"), QStringLiteral("top")}));
    }

    void defaultOrphanSelectionMatchesPacmanQdtOnThisMachine()
    {
        if (!QFile::exists(QStringLiteral("/var/lib/pacman/local"))) {
            QSKIP("no pacman database");
        }
        QStringList removed;
        const bool hadOrphans = compareOrphansWithPacman(QStringLiteral("/"), QStringLiteral("/var/lib/pacman"),
                                                         QStringLiteral("/etc/pacman.conf"), &removed);
        if (QTest::currentTestFailed()) {
            return;
        }
        if (!hadOrphans) {
            QSKIP("this machine has no orphans; the (empty) selection matched pacman -Qdt");
        }
        qInfo("default cleanup selection = pacman -Qdt; removing it frees %d packages", int(removed.size()));
    }

    // `pacman -Rsp` is what the plan has to agree with, blocked or not.
    void agreesWithPacmanOnRealPackages()
    {
        if (!QFile::exists(QStringLiteral("/var/lib/pacman/local"))) {
            QSKIP("no pacman database");
        }
        AlpmBackend backend(QStringLiteral("/"), QStringLiteral("/var/lib/pacman"), QString());
        const SystemGraph g = SystemGraph::build(backend.readInventory());
        QList<int> candidates;
        for (int i = 0; i < g.nodeCount(); ++i) {
            if (g.item(i).ref.source == Source::Native) {
                candidates.append(i);
            }
        }
        int compared = 0, agreed = 0;
        const int step = qMax(1, int(candidates.size()) / 60);
        for (int k = 0; k < candidates.size() && compared < 40; k += step) {
            const int node = candidates.at(k);
            QProcess p;
            p.start(QStringLiteral("pacman"), {QStringLiteral("-Rsp"), QStringLiteral("--print-format"),
                                               QStringLiteral("%n"), g.item(node).name});
            QVERIFY(p.waitForFinished(30000));
            const RemovalPreview plan = planRemoval(g, {node}, true, false);
            const bool pacmanRefuses = p.exitCode() != 0;
            ++compared;
            if (pacmanRefuses) {
                QVERIFY2(plan.blocked(),
                         qPrintable(g.item(node).name + QStringLiteral(": pacman refuses but we say it is fine")));
                ++agreed;
                continue;
            }
            QVERIFY2(!plan.blocked(),
                     qPrintable(g.item(node).name + QStringLiteral(": we say blocked but pacman proceeds")));
            QSet<QString> expected, got;
            for (const QByteArray &l : p.readAllStandardOutput().split('\n')) {
                if (!l.trimmed().isEmpty()) {
                    expected.insert(QString::fromUtf8(l.trimmed()));
                }
            }
            for (int v : plan.toRemove) {
                got.insert(g.item(v).name);
            }
            QVERIFY2(got == expected, qPrintable(g.item(node).name));
            ++agreed;
        }
        qInfo("removal plan agreed with pacman -Rsp on %d of %d packages", agreed, compared);
        QCOMPARE(agreed, compared);
        QVERIFY(compared >= 30);
    }
};

QTEST_GUILESS_MAIN(RemovalPlannerTest)
#include "tst_removalplanner.moc"

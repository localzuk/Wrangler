// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"
#include "model/RemovalController.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

// The fixture inventory has a native chain (krita/kate/firefox over qt6-base, mesa, libva...), Flatpaks with shared
// runtimes, snaps with a shared base, an AppImage, and one orphan. Everything runs in dry-run mode.
class RemovalControllerTest : public QObject
{
    Q_OBJECT
    FakeBackend backend;
    ItemListModel inventory;
    JobQueue queue;
    QTemporaryDir dir;
    RemovalController *ctl = nullptr;

    static QString key(Source s, const char *id) { return ItemListModel::refKey({s, QString::fromLatin1(id)}); }

  private Q_SLOTS:
    void initTestCase()
    {
        inventory.setBackend(&backend);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        QVERIFY(loaded.count() > 0 || loaded.wait(2000));
        ctl = new RemovalController(&inventory, &queue, Executors(Executors::DryRun),
                                    AppImagePaths::sandbox(dir.path()), this);
        QVERIFY(ctl->dryRun());
    }

    void previewShowsWhatGoesAndWhatStays()
    {
        // kate needs qt6-base, which krita and the rest of the stack also need.
        QVariantMap p = ctl->preview({key(Source::Native, "kate")}, true, false);
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        QCOMPARE(p.value(QStringLiteral("count")).toInt(), 1); // qt6-base stays: krita still needs it
        QVERIFY(p.value(QStringLiteral("keptNames")).toStringList().contains(QStringLiteral("qt6-base")));
        QCOMPARE(p.value(QStringLiteral("commands")).toStringList(), QStringList{QStringLiteral("pacman -R -- kate")});

        // "Also config" turns on pacman -n.
        p = ctl->preview({key(Source::Native, "kate")}, true, true);
        QCOMPARE(p.value(QStringLiteral("commands")).toStringList(), QStringList{QStringLiteral("pacman -Rn -- kate")});

        // Only the target, versus the target plus what only it keeps alive.
        const QString firefox =
            key(Source::Native, "firefox"); // needs libva and ttf-dejavu; mesa is shared with qt6-base
        QVERIFY(ctl->preview({firefox}, true, false).value(QStringLiteral("count")).toInt() >
                ctl->preview({firefox}, false, false).value(QStringLiteral("count")).toInt());
        QCOMPARE(ctl->preview({firefox}, false, false).value(QStringLiteral("count")).toInt(), 1);
    }

    void aPreviewNeverQueuesAnything()
    {
        const int before = queue.rowCount();
        ctl->preview({key(Source::Native, "firefox")}, true, false);
        ctl->previewSection(QStringLiteral("orphans"), {});
        QCOMPARE(queue.rowCount(), before);
    }

    void removingSomethingStillNeededIsBlockedAndQueuesNothing()
    {
        const QVariantMap p = ctl->preview({key(Source::Native, "qt6-base")}, false, false);
        QVERIFY(!p.value(QStringLiteral("ok")).toBool());
        QVERIFY(p.value(QStringLiteral("blocked")).toBool());
        QStringList blockers;
        for (const QVariant &b : p.value(QStringLiteral("blockers")).toList()) {
            blockers << b.toMap().value(QStringLiteral("name")).toString();
        }
        QVERIFY(blockers.contains(QStringLiteral("krita")) && blockers.contains(QStringLiteral("kate")));
        const int before = queue.rowCount();
        QCOMPARE(ctl->remove({key(Source::Native, "qt6-base")}, false, false), 0);
        QCOMPARE(queue.rowCount(), before);
    }

    void aSharedFlatpakRuntimeIsKeptWhileAnotherAppUsesIt()
    {
        // Both Krita and VLC use the KDE runtime; removing one app must not take the runtime with it.
        const QVariantMap p = ctl->preview({key(Source::Flatpak, "org.kde.krita")}, true, false);
        QCOMPARE(p.value(QStringLiteral("count")).toInt(), 1);
        QVERIFY(
            p.value(QStringLiteral("commands")).toStringList().first().startsWith(QStringLiteral("flatpak uninstall")));
    }

    void removalIsQueuedPerSourceInDryRunAndChangesNothing()
    {
        const int before = queue.rowCount();
        // A native app, a Flatpak and a snap in one request: three managers, three jobs.
        const int jobs = ctl->remove(
            {key(Source::Native, "htop"), key(Source::Flatpak, "org.videolan.VLC"), key(Source::Snap, "spotify")},
            false, false);
        QCOMPARE(jobs, 3);
        QCOMPARE(queue.rowCount(), before + 3);
        QTRY_COMPARE_WITH_TIMEOUT(queue.activeCount(), 0, 10000);
        for (int i = before; i < queue.rowCount(); ++i) {
            QCOMPARE(queue.data(queue.index(i), JobQueue::StateRole).toInt(), int(JobQueue::Succeeded));
            QVERIFY(queue.data(queue.index(i), JobQueue::SummaryRole).toString().contains(QStringLiteral("Dry run")));
            QVERIFY(!queue.data(queue.index(i), JobQueue::LogRole).toString().isEmpty());
        }
        // The inventory is exactly as it was: dry run touched nothing.
        QVERIFY(!inventory.details(key(Source::Native, "htop")).isEmpty());
    }

    void appImagesAreNotRemovedFromHere()
    {
        const QVariantMap p = ctl->preview({key(Source::AppImage, "curseforge")}, false, false);
        QVERIFY(!p.value(QStringLiteral("ok")).toBool());
        QVERIFY(p.value(QStringLiteral("warnings"))
                    .toStringList()
                    .join(QLatin1Char(' '))
                    .contains(QStringLiteral("AppImages page")));
        const int before = queue.rowCount();
        QCOMPARE(ctl->remove({key(Source::AppImage, "curseforge")}, false, false), 0);
        QCOMPARE(queue.rowCount(), before);
    }

    void cleanupListsOrphansAndOnlyAcceptsOfferedKeys()
    {
        QSignalSpy scanned(ctl, &RemovalController::sectionsChanged);
        ctl->scan();
        QVERIFY(scanned.wait(20000));
        QStringList ids;
        QVariantMap orphans;
        for (const QVariant &s : ctl->sections()) {
            ids << s.toMap().value(QStringLiteral("id")).toString();
            if (ids.last() == QLatin1String("orphans")) {
                orphans = s.toMap();
            }
        }
        for (const char *id :
             {"orphans", "flatpak-unused", "snap-unused", "snap-revisions", "pacman-cache", "launchers"}) {
            QVERIFY2(ids.contains(QLatin1String(id)), id);
        }
        const QVariantList items = orphans.value(QStringLiteral("items")).toList();
        // old-helper-lib: nothing needs it. python-numpy: nothing hard-requires it either, but krita lists it as
        // optional (so `pacman -Qdt` would not list it); it is offered but starts unticked.
        QCOMPARE(items.size(), 2);
        QHash<QString, QVariantMap> byName;
        for (const QVariant &i : items) {
            byName.insert(i.toMap().value(QStringLiteral("name")).toString(), i.toMap());
        }
        QVERIFY(byName.value(QStringLiteral("old-helper-lib")).value(QStringLiteral("selected")).toBool());
        QVERIFY(!byName.value(QStringLiteral("python-numpy")).value(QStringLiteral("selected")).toBool());
        QVERIFY(byName.value(QStringLiteral("python-numpy"))
                    .value(QStringLiteral("detail"))
                    .toString()
                    .contains(QStringLiteral("krita")));

        // A key the scan never offered is ignored, even if it names a real, needed package.
        const int before = queue.rowCount();
        QCOMPARE(ctl->cleanSection(QStringLiteral("orphans"), {key(Source::Native, "qt6-base")}), 0);
        QCOMPARE(queue.rowCount(), before);
        QVERIFY(!ctl->previewSection(QStringLiteral("orphans"), {key(Source::Native, "qt6-base")})
                     .value(QStringLiteral("ok"))
                     .toBool());

        const QVariantMap p = ctl->previewSection(QStringLiteral("orphans"), {key(Source::Native, "old-helper-lib")});
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        QCOMPARE(ctl->cleanSection(QStringLiteral("orphans"), {key(Source::Native, "old-helper-lib")}), 1);
        QTRY_COMPARE_WITH_TIMEOUT(queue.activeCount(), 0, 10000);
    }
};

QTEST_GUILESS_MAIN(RemovalControllerTest)
#include "tst_removalcontroller.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"
#include "FakeServers.h"
#include "model/HistoryModel.h"
#include "model/UpdateController.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

class UpdatesTest : public QObject
{
    Q_OBJECT

    struct Env {
        ScratchRoot root;
        QTemporaryDir state;
        QTemporaryDir sockDir;
        std::unique_ptr<fakes::FakeSnapd> snapd;
        JobQueue queue;
        Preferences *prefs = nullptr;
        HistoryModel *history = nullptr;
        UpdateController *updates = nullptr;
        std::unique_ptr<QObject> owner = std::make_unique<QObject>();
        QString sock;

        // A finished job starts a fresh check by itself, which asks the fake snapd. Let it end while this thread can
        // still answer: otherwise ~UpdateController waits for it, the fake cannot reply, and snapd's deadline runs out.
        ~Env()
        {
            if (updates) {
                QTRY_VERIFY_WITH_TIMEOUT(!updates->checking(), 30000);
            }
        }

        void init(Executors::Mode mode, const QList<ScratchRoot::Pkg> &installed, const QList<ScratchRoot::Pkg> &repo,
                  const QStringList &ignore = {})
        {
            QVERIFY(root.install(installed));
            QVERIFY(root.makeRepo(QStringLiteral("testrepo"), repo));
            QVERIFY(Alpm::refreshDatabases(root.ctx).ok);
            sock = sockDir.filePath(QStringLiteral("snapd.socket"));
            snapd = std::make_unique<fakes::FakeSnapd>(sock);
            prefs = new Preferences(state.filePath(QStringLiteral("rc")), owner.get());
            prefs->setEnabledSources(
                {QStringLiteral("Native"), QStringLiteral("Snap")}); // never ask the live Flatpak remote from a test
            history = new HistoryModel(owner.get());
            HistoryModel::Sources hs;
            hs.pacmanLog = state.filePath(QStringLiteral("pacman.log"));
            hs.flatpak = false;
            hs.snapSocket = sock;
            history->setSources(hs);
            root.ctx.ignorePkgs = ignore; // pacman.conf's IgnorePkg: planning and upgrading must both see it
            Executors ex(mode);
            ex.setAlpmContext(root.ctx);
            ex.setSnapSocket(sock);
            updates = new UpdateController(&queue, ex, prefs, history, owner.get());
            updates->setNativeContext(root.ctx);
            updates->setSnapSocket(sock);
        }

        void scriptSnap()
        {
            snapd->script[QStringLiteral("GET /v2/snaps")] = {
                {200, "{\"result\":[{\"name\":\"firefox\",\"version\":\"1\",\"revision\":\"10\"},{\"name\":\"core22\","
                      "\"version\":\"22\",\"revision\":\"7\"}]}"}};
            snapd->script[QStringLiteral("GET /v2/find?select=refresh")] = {
                {200, "{\"result\":[{\"name\":\"firefox\",\"version\":\"2\",\"revision\":\"11\",\"download-size\":5000,"
                      "\"channel\":\"stable\"},"
                      "{\"name\":\"core22\",\"version\":\"22\",\"revision\":\"7\",\"download-size\":900},{\"name\":"
                      "\"stranger\",\"version\":\"1\",\"revision\":\"1\"}]}"}};
            snapd->script[QStringLiteral("POST /v2/snaps")] = {{202, "{\"change\":\"21\"}"}};
            snapd->script[QStringLiteral("GET /v2/changes/21")] = {
                {200, "{\"result\":{\"ready\":true,\"status\":\"Done\",\"tasks\":[]}}"}};
        }

        QVariantMap checkNow()
        {
            QSignalSpy done(updates, &UpdateController::checked);
            updates->check();
            if (done.isEmpty()) {
                done.wait(30000);
            }
            return updates->summary();
        }
    };

    static void waitIdle(JobQueue &q) { QTRY_COMPARE_WITH_TIMEOUT(q.activeCount(), 0, 30000); }

  private Q_SLOTS:
    void combinedCheckListsEverySourceAndCountsTheRealUpdates()
    {
        Env e;
        e.init(Executors::DryRun,
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")},
                {QStringLiteral("beta"), QStringLiteral("1.0-1")},
                {QStringLiteral("steady"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")},
                {QStringLiteral("beta"), QStringLiteral("2.0-1")},
                {QStringLiteral("steady"), QStringLiteral("1.0-1")}});
        e.scriptSnap();
        const QVariantMap s = e.checkNow();
        const QVariantMap nat = s.value(QStringLiteral("native")).toMap();
        QVERIFY2(nat.value(QStringLiteral("ok")).toBool(), qPrintable(nat.value(QStringLiteral("error")).toString()));
        QCOMPARE(nat.value(QStringLiteral("count")).toInt(), 2);
        QVERIFY(nat.value(QStringLiteral("downloadBytes")).toLongLong() > 0);
        QStringList names;
        for (const QVariant &i : nat.value(QStringLiteral("items")).toList()) {
            const QVariantMap m = i.toMap();
            names << m.value(QStringLiteral("name")).toString();
            QCOMPARE(m.value(QStringLiteral("old")).toString(), QStringLiteral("1.0-1"));
        }
        names.sort();
        QCOMPARE(names, (QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}));
        QVERIFY(!nat.value(QStringLiteral("rebootAdvised")).toBool());

        const QVariantMap snap = s.value(QStringLiteral("snap")).toMap();
        QCOMPARE(snap.value(QStringLiteral("items")).toList().size(),
                 1); // core22 is current and "stranger" is not installed
        QCOMPARE(snap.value(QStringLiteral("items")).toList().first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("firefox"));
        QVERIFY(!s.value(QStringLiteral("flatpak")).toMap().value(QStringLiteral("enabled")).toBool());
        QCOMPARE(s.value(QStringLiteral("total")).toMap().value(QStringLiteral("count")).toInt(), 3);
        QCOMPARE(e.updates->updateCount(), 3);
        QVERIFY(s.value(QStringLiteral("total")).toMap().value(QStringLiteral("downloadBytes")).toLongLong() > 5000);
    }

    void steamUpdatesAreListedFromItsOwnRecordsButNeverRunByWrangler()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}});
        e.scriptSnap();
        // A made-up home with Steam's manifests: one fully up to date, one with an update waiting.
        const QString apps = e.state.filePath(QStringLiteral("home/.local/share/Steam/steamapps"));
        QVERIFY(QDir().mkpath(apps));
        auto manifest = [&](const char *id, const char *name, int flags, qint64 todo, qint64 done) {
            QFile f(apps + QStringLiteral("/appmanifest_") + QLatin1String(id) + QStringLiteral(".acf"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(
                QStringLiteral(
                    "\"AppState\"\n{\n\t\"appid\"\t\t\"%1\"\n\t\"name\"\t\t\"%2\"\n\t\"StateFlags\"\t\t\"%3\"\n"
                    "\t\"installdir\"\t\t\"x\"\n\t\"BytesToDownload\"\t\t\"%4\"\n\t\"BytesDownloaded\"\t\t\"%5\"\n}\n")
                    .arg(QLatin1String(id), QLatin1String(name))
                    .arg(flags)
                    .arg(todo)
                    .arg(done)
                    .toUtf8());
        };
        manifest("1", "Current Game", 4, 0, 0);
        manifest("2", "Waiting Game", 6, 1000, 0);
        manifest("3", "Half Downloaded", 6, 1000, 400);
        // Without a home to look in, Steam is not consulted at all.
        QVERIFY(!e.checkNow().value(QStringLiteral("steam")).toMap().value(QStringLiteral("enabled")).toBool());

        e.updates->setGamePaths({e.state.filePath(QStringLiteral("home"))});
        const QVariantMap s = e.checkNow();
        const QVariantMap steam = s.value(QStringLiteral("steam")).toMap();
        QVERIFY(steam.value(QStringLiteral("enabled")).toBool());
        const QVariantList items = steam.value(QStringLiteral("items")).toList();
        QCOMPARE(items.size(), 2); // only the games Steam says need an update
        QMap<QString, double> bytes;
        for (const QVariant &i : items) {
            bytes.insert(i.toMap().value(QStringLiteral("name")).toString(),
                         i.toMap().value(QStringLiteral("bytes")).toDouble());
        }
        QCOMPARE(bytes.value(QStringLiteral("Waiting Game")), 1000.0);
        QCOMPARE(bytes.value(QStringLiteral("Half Downloaded")), 600.0); // what is still to come
        QCOMPARE(steam.value(QStringLiteral("downloadBytes")).toDouble(), 1600.0);
        // They count as waiting updates (with the one snap), but "update everything" does not download them.
        QCOMPARE(s.value(QStringLiteral("total")).toMap().value(QStringLiteral("count")).toInt(), 3);
        QCOMPARE(e.updates->updateCount(), 3);
        QCOMPARE(s.value(QStringLiteral("total")).toMap().value(QStringLiteral("downloadBytes")).toLongLong(),
                 qint64(5000)); // the snap only
    }

    void updatingRunsOneWholeSystemUpgradeAndTheSelectedRest()
    {
        Env e;
        e.init(Executors::Direct,
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}, {QStringLiteral("beta"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}, {QStringLiteral("beta"), QStringLiteral("2.0-1")}});
        e.scriptSnap();
        e.checkNow();
        const int queued = e.updates->updateAll(true, {}, {QStringLiteral("snap:firefox")});
        QCOMPARE(queued, 2);
        waitIdle(e.queue);
        // The whole system moved together.
        QCOMPARE(e.root.version(QStringLiteral("alpha")), QStringLiteral("1.1-1"));
        QCOMPARE(e.root.version(QStringLiteral("beta")), QStringLiteral("2.0-1"));
        // And the snap refresh asked snapd for exactly the selected snap.
        const auto reqs = e.snapd->requests;
        const auto post =
            std::find_if(reqs.cbegin(), reqs.cend(), [](const auto &r) { return r.method == QLatin1String("POST"); });
        QVERIFY(post != reqs.cend());
        QCOMPARE(post->path, QStringLiteral("/v2/snaps"));
        const QJsonObject body = QJsonDocument::fromJson(post->body).object();
        QCOMPARE(body.value(QLatin1String("action")).toString(), QStringLiteral("refresh"));
        QCOMPARE(body.value(QLatin1String("snaps")).toArray().first().toString(), QStringLiteral("firefox"));
        // Afterwards the check runs again by itself and finds nothing left for pacman.
        QTRY_COMPARE_WITH_TIMEOUT(
            e.updates->summary().value(QStringLiteral("native")).toMap().value(QStringLiteral("count")).toInt(), 0,
            30000);
    }

    void onlyWhatTheLastCheckOfferedCanBeUpdated()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}});
        e.scriptSnap();
        e.checkNow();
        const int before = e.queue.rowCount();
        QCOMPARE(e.updates->updateAll(false, {QStringLiteral("flatpak:app/not.offered/x86_64/stable@system")},
                                      {QStringLiteral("snap:ghost"), QStringLiteral("snap:../etc")}),
                 0);
        QCOMPARE(e.queue.rowCount(), before);
        QCOMPARE(e.updates->updateAll(false, {}, {}), 0);
    }

    void aNativeUpdateWithoutAnythingPendingQueuesNothing()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}});
        e.scriptSnap();
        e.snapd->script[QStringLiteral("GET /v2/find?select=refresh")] = {{200, "{\"result\":[]}"}};
        e.checkNow();
        QCOMPARE(e.updates->updateCount(), 0);
        QCOMPARE(e.updates->updateAll(true, {}, {}), 0);
    }

    // A new package takes over from an installed one that pacman would leave in place: shown, and removed in the same
    // update only when the user agrees.
    void packagesTakenOverAreShownAndRemovedOnlyWhenAgreed()
    {
        Env e;
        ScratchRoot::Pkg old{QStringLiteral("oldlib"), QStringLiteral("1.0-5.4")};
        old.explicitReason = false;
        old.extraFiles = {QStringLiteral("usr/lib/liblib.so")};
        ScratchRoot::Pkg user{QStringLiteral("user")};
        user.depends = {QStringLiteral("oldlib")};
        ScratchRoot::Pkg merged{QStringLiteral("lib"), QStringLiteral("1.0-6")};
        merged.provides = {QStringLiteral("oldlib=1.0-6")};
        merged.conflicts = {QStringLiteral("oldlib<=1.0-5")};
        merged.extraFiles = {QStringLiteral("usr/lib/liblib.so")};
        ScratchRoot::Pkg app{QStringLiteral("app"), QStringLiteral("2.0-1")};
        app.depends = {QStringLiteral("lib")};
        e.init(Executors::Direct, {old, user, {QStringLiteral("app"), QStringLiteral("1.0-1")}}, {merged, app, user});
        e.scriptSnap();
        e.snapd->script[QStringLiteral("GET /v2/find?select=refresh")] = {{200, "{\"result\":[]}"}};
        e.checkNow();
        const QVariantList takeovers =
            e.updates->summary().value(QStringLiteral("native")).toMap().value(QStringLiteral("takeovers")).toList();
        QCOMPARE(takeovers.size(), 1);
        QCOMPARE(takeovers.first().toMap().value(QStringLiteral("by")).toString(), QStringLiteral("lib"));
        QCOMPARE(takeovers.first().toMap().value(QStringLiteral("packages")).toStringList(),
                 QStringList{QStringLiteral("oldlib")});

        QCOMPARE(e.updates->updateAll(true, {}, {}), 1); // not agreed: pacman stops on the shared file
        waitIdle(e.queue);
        QVERIFY(e.root.installed(QStringLiteral("oldlib")));
        QCOMPARE(e.root.version(QStringLiteral("app")), QStringLiteral("1.0-1"));

        e.checkNow();
        QCOMPARE(e.updates->updateAll(true, {}, {}, true), 1);
        waitIdle(e.queue);
        QVERIFY(!e.root.installed(QStringLiteral("oldlib")));
        QCOMPARE(e.root.version(QStringLiteral("app")), QStringLiteral("2.0-1"));
        QVERIFY(e.root.installed(QStringLiteral("user")));
    }

    void aChangedPlanStopsTheWholeUpgradeAndNothingMoves()
    {
        Env e;
        e.init(
            Executors::Direct,
            {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}, {QStringLiteral("gamma"), QStringLiteral("1.0-1")}},
            {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}, {QStringLiteral("gamma"), QStringLiteral("1.0-1")}});
        e.scriptSnap();
        e.snapd->script[QStringLiteral("GET /v2/find?select=refresh")] = {{200, "{\"result\":[]}"}};
        e.checkNow(); // the preview says: alpha only

        // The databases move on before the user confirms: gamma now has an update too. (libalpm compares file times
        // in whole seconds, so let a second pass or it rightly thinks the database is unchanged.)
        QTest::qWait(1200);
        QVERIFY(e.root.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("alpha"), QStringLiteral("1.1-1")},
                                                             {QStringLiteral("gamma"), QStringLiteral("2.0-1")}}));
        QVERIFY(Alpm::refreshDatabases(e.root.ctx).ok);
        QCOMPARE(e.updates->updateAll(true, {}, {}), 1);
        waitIdle(e.queue);
        QCOMPARE(e.root.version(QStringLiteral("alpha")), QStringLiteral("1.0-1")); // not even the part the user saw
        QCOMPARE(e.root.version(QStringLiteral("gamma")), QStringLiteral("1.0-1"));
        QVERIFY(e.queue.data(e.queue.index(e.queue.rowCount() - 1), JobQueue::SummaryRole)
                    .toString()
                    .contains(QStringLiteral("plan changed")));
    }

    void systemFlatpaksJoinThePacmanUpdateInOneTaskAndUserOnesStaySeparate()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}});
        e.checkNow();
        const FlatpakRefId system{QStringLiteral("app"), QStringLiteral("org.kde.krita"), QStringLiteral("x86_64"),
                                  QStringLiteral("stable"), QStringLiteral("system")};
        const FlatpakRefId user{QStringLiteral("app"), QStringLiteral("org.gnome.Foo"), QStringLiteral("x86_64"),
                                QStringLiteral("stable"), QStringLiteral("user")};
        e.updates->setOfferedFlatpaks(
            {{QStringLiteral("flatpak:sys"), system}, {QStringLiteral("flatpak:user"), user}});
        // A dry run records what each task would run, so the log says what went into which task.
        auto log = [&](int id) {
            const QVariant v = e.queue.job(id).value(QStringLiteral("log"));
            return v.typeId() == QMetaType::QStringList ? v.toStringList().join(QLatin1Char('\n')) : v.toString();
        };

        // Pacman and the system-wide Flatpak share one task (one privileged call, so one password); the user's own
        // Flatpak is its own task, and needs none.
        QCOMPARE(e.updates->updateAll(true, {QStringLiteral("flatpak:sys"), QStringLiteral("flatpak:user")}, {}), 2);
        waitIdle(e.queue);
        const QString first = log(1);
        QVERIFY(first.contains(QStringLiteral("pacman -Sy")));
        QVERIFY(first.contains(QStringLiteral("pacman -Su")));
        QVERIFY(first.contains(QStringLiteral("flatpak update --system -y app/org.kde.krita/x86_64/stable")));
        QVERIFY(!first.contains(QStringLiteral("org.gnome.Foo")));
        QVERIFY(e.queue.job(1).value(QStringLiteral("title")).toString().contains(QStringLiteral("1 Flatpak")));
        const QString second = log(2);
        QVERIFY(second.contains(QStringLiteral("org.gnome.Foo")));
        QVERIFY(!second.contains(QStringLiteral("org.kde.krita")));

        // Only a system Flatpak ticked: still the privileged task, with no pacman in it.
        QCOMPARE(e.updates->updateAll(false, {QStringLiteral("flatpak:sys")}, {}), 1);
        waitIdle(e.queue);
        const QString only = log(3);
        QVERIFY(only.contains(QStringLiteral("flatpak update --system")));
        QVERIFY(!only.contains(QStringLiteral("pacman")));
    }

    void snapsGoFirstAndThePasswordTaskWaitsForThem()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}});
        e.scriptSnap();
        e.checkNow();
        const FlatpakRefId user{QStringLiteral("app"), QStringLiteral("org.gnome.Foo"), QStringLiteral("x86_64"),
                                QStringLiteral("stable"), QStringLiteral("user")};
        e.updates->setOfferedFlatpaks({{QStringLiteral("flatpak:user"), user}});
        QCOMPARE(e.updates->updateAll(true, {QStringLiteral("flatpak:user")}, {QStringLiteral("snap:firefox")}), 3);
        // The snap refresh is queued first; the pacman task (which asks for a password) is queued behind it.
        QCOMPARE(e.queue.job(1).value(QStringLiteral("sourceName")).toString(), QStringLiteral("Snap"));
        QVERIFY(e.queue.job(2).value(QStringLiteral("title")).toString().contains(QStringLiteral("Update the system")));
        // Started and finished in that order.
        waitIdle(e.queue);
        QVERIFY(e.queue.job(1).value(QStringLiteral("startedMs")).toDouble() <=
                e.queue.job(2).value(QStringLiteral("startedMs")).toDouble());
        QVERIFY(e.queue.job(1).value(QStringLiteral("finished")).toString().size() > 0);
        QCOMPARE(e.queue.stateOf(2), JobQueue::Succeeded);
        QCOMPARE(e.queue.stateOf(3), JobQueue::Succeeded); // the user's own Flatpaks needed no one's turn
    }

    void heldBackPackagesAndRestartAdviceAreSurfaced()
    {
        Env e;
        e.init(
            Executors::Direct,
            {{QStringLiteral("pinned"), QStringLiteral("1.0-1")}, {QStringLiteral("linux"), QStringLiteral("6.1-1")}},
            {{QStringLiteral("pinned"), QStringLiteral("2.0-1")}, {QStringLiteral("linux"), QStringLiteral("6.2-1")}},
            {QStringLiteral("pinned")});
        e.scriptSnap();
        const QVariantMap nat = e.checkNow().value(QStringLiteral("native")).toMap();
        QCOMPARE(nat.value(QStringLiteral("heldBack")).toStringList(), QStringList{QStringLiteral("pinned")});
        QVERIFY(nat.value(QStringLiteral("rebootAdvised")).toBool());

        QSignalSpy restart(e.updates, &UpdateController::restartAdvised);
        QCOMPARE(e.updates->updateAll(true, {}, {}), 1);
        waitIdle(e.queue);
        QCOMPARE(e.root.version(QStringLiteral("linux")), QStringLiteral("6.2-1"));
        QCOMPARE(e.root.version(QStringLiteral("pinned")), QStringLiteral("1.0-1")); // IgnorePkg is honoured
        QTRY_COMPARE_WITH_TIMEOUT(restart.count(), 1, 5000);
    }

    void dryRunNeverChangesAnything()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.1-1")}});
        e.scriptSnap();
        e.checkNow();
        QCOMPARE(e.updates->updateAll(true, {}, {QStringLiteral("snap:firefox")}), 2);
        waitIdle(e.queue);
        QCOMPARE(e.root.version(QStringLiteral("alpha")), QStringLiteral("1.0-1"));
        QVERIFY(std::none_of(e.snapd->requests.cbegin(), e.snapd->requests.cend(),
                             [](const auto &r) { return r.method == QLatin1String("POST"); }));
        // Snap first, then the system update.
        QVERIFY(e.queue.logOf(1).join(QLatin1Char('\n')).contains(QStringLiteral("snap refresh firefox")));
        QVERIFY(e.queue.logOf(2).join(QLatin1Char('\n')).contains(QStringLiteral("pacman -Su")));
    }

    void newsIsMarkedRecentRelativeToTheLastUpgrade()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}});
        QFile log(e.state.filePath(QStringLiteral("pacman.log")));
        QVERIFY(log.open(QIODevice::WriteOnly));
        log.write("[2026-11-05T10:00:00+0000] [ALPM] upgraded alpha (0.9-1 -> 1.0-1)\n");
        log.close();
        QSignalSpy loaded(e.history, &HistoryModel::loaded);
        e.history->reload();
        QVERIFY(loaded.wait(10000));
        QCOMPARE(e.history->lastUpgrade().toUTC().date(), QDate(2026, 11, 5));

        fakes::FakeServer srv;
        srv.routes[QStringLiteral("/news")] = {
            200, "application/xml",
            "<rss><channel>"
            "<item><title>Needs manual intervention</title><pubDate>Thu, 12 Nov 2026 10:00:00 "
            "+0000</pubDate><description>Do this first.</description></item>"
            "<item><title>Old post</title><pubDate>Mon, 02 Nov 2026 10:00:00 "
            "+0000</pubDate><description>Ancient.</description></item>"
            "</channel></rss>"};
        e.updates->setNewsFeeds({{QStringLiteral("Fake"), srv.base() + QStringLiteral("/news")}});
        QSignalSpy changed(e.updates, &UpdateController::newsChanged);
        e.updates->checkNews();
        QTRY_VERIFY_WITH_TIMEOUT(!e.updates->newsChecking() && !e.updates->news().isEmpty(), 15000);
        const QVariantList news = e.updates->news();
        QCOMPARE(news.size(), 2);
        QVERIFY(news.at(0).toMap().value(QStringLiteral("manual")).toBool());
        QVERIFY(news.at(0).toMap().value(QStringLiteral("recent")).toBool()); // after the last upgrade: read this first
        QVERIFY(!news.at(1).toMap().value(QStringLiteral("recent")).toBool()); // before it: already behind you

        // Switched off in Settings: no request at all.
        e.prefs->setCheckNews(false);
        srv.requested.clear();
        e.updates->checkNews();
        QTest::qWait(200);
        QVERIFY(srv.requested.isEmpty());
    }

    void historyFiltersAndMergesSources()
    {
        Env e;
        e.init(Executors::DryRun, {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}},
               {{QStringLiteral("alpha"), QStringLiteral("1.0-1")}});
        QFile log(e.state.filePath(QStringLiteral("pacman.log")));
        QVERIFY(log.open(QIODevice::WriteOnly));
        log.write("[2026-11-05T10:00:00+0000] [ALPM] installed krita (6.0-1)\n"
                  "[2026-11-06T10:00:00+0000] [ALPM] upgraded krita (6.0-1 -> 6.1-1)\n"
                  "[2026-11-07T10:00:00+0000] [ALPM] removed oldthing (1.0-1)\n");
        log.close();
        e.snapd->script[QStringLiteral("GET /v2/changes?select=all")] = {
            {200, "{\"result\":[{\"kind\":\"install-snap\",\"status\":\"Done\",\"ready-time\":\"2026-11-06T12:00:00Z\","
                  "\"data\":{\"snap-names\":[\"krita\"]}}]}"}};
        QSignalSpy loaded(e.history, &HistoryModel::loaded);
        e.history->reload();
        QVERIFY(loaded.wait(10000));
        QCOMPARE(e.history->count(), 4);
        // Newest first, across sources: removal (7th), snap install (6th 12:00), pacman upgrade (6th 10:00), install.
        QCOMPARE(e.history->index(0).data(HistoryModel::NameRole).toString(), QStringLiteral("oldthing"));
        QCOMPARE(e.history->index(1).data(HistoryModel::SourceNameRole).toString(), sourceName(Source::Snap));
        QCOMPARE(e.history->index(2).data(HistoryModel::ChangeRole).toString(), QStringLiteral("6.0-1 → 6.1-1"));

        e.history->setText(QStringLiteral("krita"));
        QCOMPARE(e.history->count(), 3);
        e.history->setAction(QStringLiteral("upgrade"));
        QCOMPARE(e.history->count(), 1);
        e.history->setAction({});
        e.history->setSourceMask(1 << int(Source::Snap));
        QCOMPARE(e.history->count(), 1);
        e.history->setSourceMask(0xFFFF);
        e.history->setText({});
        QCOMPARE(e.history->count(), 4);

        // The per-item view used by the detail page.
        QCOMPARE(e.history->entriesFor(int(Source::Native), QStringLiteral("krita")).size(), 2);
        QCOMPARE(e.history->entriesFor(int(Source::Snap), QStringLiteral("krita")).size(), 1);
        QVERIFY(e.history->entriesFor(int(Source::Native), QStringLiteral("nothing")).isEmpty());
    }

    void updatePreferencesAreBoundedAndPersisted()
    {
        QTemporaryDir d;
        const QString f = d.filePath(QStringLiteral("rc"));
        {
            Preferences p(f);
            QVERIFY(p.checkNews());
            QVERIFY(!p.trayEnabled());
            QCOMPARE(p.updateCheckHours(), 6);
            p.setUpdateCheckHours(0);
            QCOMPARE(p.updateCheckHours(), 1);
            p.setUpdateCheckHours(100000);
            QCOMPARE(p.updateCheckHours(), 168);
            p.setTrayEnabled(true);
            p.setCheckNews(false);
        }
        const Preferences q(f);
        QVERIFY(q.trayEnabled());
        QVERIFY(!q.checkNews());
        QCOMPARE(q.updateCheckHours(), 168);
    }
};

QTEST_GUILESS_MAIN(UpdatesTest)
#include "tst_updates.moc"

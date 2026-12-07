// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"
#include "AppImageFixtures.h"
#include "FakeServers.h"
#include "appimage/HubInstallJob.h"
#include "backends/CompositeBackend.h"
#include "backends/alpm/AlpmBackend.h"
#include "backends/appimage/AppImageBackend.h"
#include "backends/fake/FakeBackend.h"
#include "model/InstallController.h"

#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
CatalogEntry native(const char *pkg, const char *name, const char *summary, const char *asId = "", bool appdata = false)
{
    CatalogEntry e;
    e.ref = {Source::Native, QString::fromLatin1(pkg)};
    e.name = QString::fromLatin1(name);
    e.summary = QString::fromLatin1(summary);
    e.appstreamId = QString::fromLatin1(asId);
    e.hasAppData = appdata;
    e.categories = {QStringLiteral("Graphics")};
    return e;
}
} // namespace

// Browse, preview and install against a scratch pacman root and a file:// repository, plus fake snapd and GitHub.
class InstallTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    struct Env {
        ScratchRoot root;
        AlpmBackend *backend = nullptr;
        ItemListModel inventory;
        JobQueue queue;
        QTemporaryDir state;
        CatalogService *catalog = nullptr;
        Preferences *prefs = nullptr;
        RemovalController *removal = nullptr;
        InstallController *install = nullptr;
        QList<CatalogEntry> entries;
        QString appImageDir; // set before init: AppImages in this folder are installed too
        std::unique_ptr<QObject> owner = std::make_unique<QObject>();

        // `exec` decides what a job really does; Direct runs libalpm in the scratch root.
        void init(Executors::Mode mode, const QList<ScratchRoot::Pkg> &installed, const QList<ScratchRoot::Pkg> &repo)
        {
            QVERIFY(root.install(installed));
            QVERIFY(root.makeRepo(QStringLiteral("testrepo"), repo));
            QVERIFY(Alpm::refreshDatabases(root.ctx).ok);
            backend = new AlpmBackend(root.ctx.root, root.ctx.dbPath, QString(), owner.get());
            if (appImageDir.isEmpty()) {
                inventory.setBackend(backend);
            } else {
                auto *all = new CompositeBackend(owner.get());
                all->addBackend(backend);
                all->addBackend(new AppImageBackend({appImageDir}, state.filePath(QStringLiteral("ai.json"))));
                inventory.setBackend(all);
            }
            QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
            inventory.reload();
            QVERIFY(loaded.count() > 0 || loaded.wait(10000));

            CatalogIndex::BuildOptions opts;
            opts.readPacman = false;
            opts.readAppStream = false;
            opts.extra = entries;
            QVERIFY(CatalogIndex::rebuild(state.filePath(QStringLiteral("catalog.sqlite")), opts));
            catalog = new CatalogService(state.filePath(QStringLiteral("catalog.sqlite")), owner.get());
            prefs = new Preferences(state.filePath(QStringLiteral("rc")), owner.get());
            prefs->setAllowSnapStore(false); // never ask the real store from a test

            Executors ex(mode);
            ex.setAlpmContext(root.ctx);
            removal = new RemovalController(&inventory, &queue, ex, AppImagePaths::sandbox(state.path()), owner.get());
            install = new InstallController(catalog, &inventory, &queue, ex, removal, prefs,
                                            AppImagePaths::sandbox(state.path()), owner.get());
            install->setNativeContext(root.ctx);
        }
    };

    static QVariantMap findApp(const QVariantList &results, const QString &name)
    {
        for (const QVariant &r : results) {
            if (r.toMap().value(QStringLiteral("name")).toString() == name) {
                return r.toMap();
            }
        }
        return {};
    }

    static QString memberKey(const QVariantMap &app, int source)
    {
        for (const QVariant &m : app.value(QStringLiteral("members")).toList()) {
            if (m.toMap().value(QStringLiteral("source")).toInt() == source) {
                return m.toMap().value(QStringLiteral("key")).toString();
            }
        }
        return {};
    }

    static void waitJob(JobQueue &q, int id, JobQueue::State want)
    {
        QTRY_COMPARE_WITH_TIMEOUT(q.stateOf(id), want, 30000);
    }

    static InstallController::SwitchRequest nativeSwitch(const char *to, const char *from, bool setAside = false)
    {
        CatalogEntry t;
        t.ref = {Source::Native, QString::fromLatin1(to)};
        t.name = QString::fromLatin1(to);
        InstallController::SwitchRequest r{t, ItemListModel::refKey({Source::Native, QString::fromLatin1(from)}),
                                           QString::fromLatin1(from), Source::Flatpak};
        r.setAside = setAside;
        return r;
    }

    static QVariantMap planOf(Env &e, const QList<InstallController::SwitchRequest> &requests)
    {
        QVariantMap plan;
        bool done = false;
        e.install->planSwitches(requests, [&](const QVariantMap &p) {
            plan = p;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 20000); }();
        return plan;
    }

    static QVariantMap rowOf(const QVariantMap &plan, const QString &name)
    {
        for (const QVariant &r : plan.value(QStringLiteral("rows")).toList()) {
            if (r.toMap().value(QStringLiteral("name")).toString() == name) {
                return r.toMap();
            }
        }
        return {};
    }

    static void stray(ScratchRoot &root, const QString &rel)
    {
        QDir().mkpath(QFileInfo(root.file(rel)).absolutePath());
        QFile f(root.file(rel));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("by hand\n");
    }

  private Q_SLOTS:
    // Pages never wait on the database: what the index holds arrives a moment after the controller is made.
    void theIndexIsLookedAtOffTheUiThread()
    {
        Env e;
        e.entries = {native("newapp", "New App", "A new application", "org.example.NewApp", true)};
        e.init(Executors::DryRun, {}, {{QStringLiteral("newapp"), QStringLiteral("1.0-1")}});
        QVERIFY(!e.install->indexKnown());
        QVERIFY(!e.install->indexReady());
        QVERIFY(e.install->categories().isEmpty());
        QCOMPARE(e.install->indexInfo(), InstallController::tr("Reading the catalogue…"));
        QTRY_VERIFY_WITH_TIMEOUT(e.install->indexKnown(), 5000);
        QVERIFY(e.install->indexReady());
        QVERIFY(!e.install->categories().isEmpty());
        int graphics = -1;
        for (const QVariant &c : e.install->categories()) {
            if (c.toMap().value(QStringLiteral("key")).toString() == QStringLiteral("graphics")) {
                graphics = c.toMap().value(QStringLiteral("count")).toInt();
            }
        }
        QCOMPARE(graphics, 1);
        QVERIFY(e.install->indexInfo().startsWith(QStringLiteral("1 ")));
    }

    // A Steam game without a Linux version carries its app id for the ProtonDB badge; a native one does not.
    void windowsSteamGamesCarryTheirAppIdForProtonDb()
    {
        Env e;
        CatalogEntry windows;
        windows.ref = {Source::Game, QStringLiteral("1086940")};
        windows.name = QStringLiteral("Quest Windows");
        windows.details = QStringLiteral("Windows game: runs on Linux only through Proton");
        windows.categories = {QStringLiteral("Game")};
        CatalogEntry native = windows;
        native.ref.id = QStringLiteral("427520");
        native.name = QStringLiteral("Quest Native");
        native.details.clear();
        e.entries = {windows, native};
        e.init(Executors::DryRun, {}, {{QStringLiteral("newapp"), QStringLiteral("1.0-1")}});
        e.install->search(QStringLiteral("quest"));
        QTRY_COMPARE_WITH_TIMEOUT(e.install->results().size(), 2, 10000);
        QCOMPARE(findApp(e.install->results(), QStringLiteral("Quest Windows")).value(QStringLiteral("protonAppId")),
                 QVariant(QStringLiteral("1086940")));
        QVERIFY(findApp(e.install->results(), QStringLiteral("Quest Native"))
                    .value(QStringLiteral("protonAppId"))
                    .toString()
                    .isEmpty());
    }

    void searchGroupsSourcesAndPreferencesChooseTheRecommendedOne()
    {
        Env e;
        e.entries = {native("newapp", "New App", "A new application", "org.example.NewApp", true),
                     CatalogEntry{{Source::Flatpak, QStringLiteral("app/org.example.NewApp/x86_64/stable")},
                                  QStringLiteral("New App"),
                                  QStringLiteral("Flatpak build"),
                                  QStringLiteral("org.example.NewApp"),
                                  {},
                                  {},
                                  0,
                                  0,
                                  QStringLiteral("flathub"),
                                  {QStringLiteral("Graphics")},
                                  {},
                                  {},
                                  {},
                                  {},
                                  {},
                                  {},
                                  true},
                     CatalogEntry{{Source::Snap, QStringLiteral("newapp")},
                                  QStringLiteral("New App"),
                                  QStringLiteral("Snap build"),
                                  {},
                                  {},
                                  {},
                                  0,
                                  0,
                                  QStringLiteral("stable"),
                                  {},
                                  {},
                                  {},
                                  {},
                                  QStringLiteral("strict")}};
        e.init(Executors::DryRun, {{QStringLiteral("installedthing")}}, {{QStringLiteral("newapp")}});

        QSignalSpy results(e.install, &InstallController::resultsChanged);
        e.install->search(QStringLiteral("new app"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("New App"));
        QCOMPARE(app.value(QStringLiteral("members")).toList().size(), 3); // one card, three ways to get it

        auto recommended = [&] {
            for (const QVariant &m :
                 findApp(e.install->results(), QStringLiteral("New App")).value(QStringLiteral("members")).toList()) {
                if (m.toMap().value(QStringLiteral("recommended")).toBool()) {
                    return m.toMap().value(QStringLiteral("source")).toInt();
                }
            }
            return -1;
        };
        QCOMPARE(recommended(), int(Source::Native)); // default order: native first

        e.prefs->setSourceOrder(
            {QStringLiteral("Flatpak"), QStringLiteral("Native"), QStringLiteral("Snap"), QStringLiteral("AppImage")});
        e.install->search(QStringLiteral("new app"));
        QTRY_COMPARE_WITH_TIMEOUT(recommended(), int(Source::Flatpak), 10000);

        // Per-category override: Graphics apps prefer snaps.
        e.prefs->setCategoryOrder(QStringLiteral("Graphics"), {QStringLiteral("Snap")});
        e.install->search(QStringLiteral("new app"));
        QTRY_COMPARE_WITH_TIMEOUT(recommended(), int(Source::Snap), 10000);
        // ...and the choice survives a restart.
        const Preferences again(e.state.filePath(QStringLiteral("rc")));
        QCOMPARE(again.orderFor({QStringLiteral("Graphics")}).first(), Source::Snap);
        QCOMPARE(again.orderFor({QStringLiteral("Office")}).first(), Source::Flatpak);
    }

    void aCategoryIsPagedAndEveryAppIsReachable()
    {
        Env e;
        for (int i = 0; i < 120; ++i) {
            const QByteArray pkg = QByteArray("pkg") + QByteArray::number(i).rightJustified(3, '0');
            const QByteArray name = QByteArray("Paged App ") + QByteArray::number(i).rightJustified(3, '0');
            e.entries.append(native(pkg.constData(), name.constData(), "An app"));
        }
        e.init(Executors::Direct, {{QStringLiteral("localdep")}}, {{QStringLiteral("repodep")}});
        QCOMPARE(e.prefs->browsePageSize(), 50);

        auto load = [&](auto action) {
            QSignalSpy results(e.install, &InstallController::resultsChanged);
            action();
            QVERIFY(results.wait(10000));
        };
        load([&] { e.install->browseCategory(QStringLiteral("graphics")); });
        QCOMPARE(e.install->categoryTotal(), 120);
        QCOMPARE(e.install->pageSize(), 50);
        QCOMPARE(e.install->pageCount(), 3);
        QCOMPARE(e.install->page(), 0);
        QCOMPARE(e.install->results().size(), 50);
        QCOMPARE(e.install->results().first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Paged App 000"));

        load([&] { e.install->goToPage(2); });
        QCOMPARE(e.install->page(), 2);
        QCOMPARE(e.install->results().size(), 20); // 120 = 50 + 50 + 20
        QCOMPARE(e.install->results().first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Paged App 100"));
        QCOMPARE(e.install->results().last().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Paged App 119"));

        load([&] { e.install->goToPage(99); }); // out of range lands on the last page
        QCOMPARE(e.install->page(), 2);

        // A bigger page keeps the first app on screen where it was, and the choice is remembered.
        load([&] { e.install->setPageSize(100); });
        QCOMPARE(e.install->page(), 1); // app 100 is the first of page 1 at 100 a page
        QCOMPARE(e.install->results().size(), 20);
        QCOMPARE(e.prefs->browsePageSize(), 100);
        load([&] { e.install->setPageSize(250); });
        QCOMPARE(e.install->page(), 0);
        QCOMPARE(e.install->results().size(), 120);
        QCOMPARE(e.install->pageCount(), 1);

        e.prefs->setBrowsePageSize(75); // only 50, 100 and 250 are offered
        QCOMPARE(e.prefs->browsePageSize(), 250);
        Preferences again(e.state.filePath(QStringLiteral("rc")));
        QCOMPARE(again.browsePageSize(), 250);

        // Searching leaves the category view: there is nothing to page.
        e.install->search(QStringLiteral("paged"));
        QCOMPARE(e.install->categoryTotal(), 0);
    }

    void aWrongMatchCanBeSplitOutAndItSticks()
    {
        Env e;
        e.entries = {native("newapp", "New App", "A new application", "org.example.NewApp", true),
                     CatalogEntry{{Source::Snap, QStringLiteral("newapp")},
                                  QStringLiteral("New App"),
                                  QStringLiteral("Not actually the same"),
                                  {},
                                  {},
                                  {},
                                  0,
                                  0,
                                  QStringLiteral("stable")}};
        e.init(Executors::DryRun, {{QStringLiteral("installedthing")}}, {{QStringLiteral("newapp")}});
        e.install->search(QStringLiteral("new app"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        QVariantMap app = findApp(e.install->results(), QStringLiteral("New App"));
        QCOMPARE(app.value(QStringLiteral("members")).toList().size(), 2);
        QVERIFY(app.value(QStringLiteral("uncertain")).toBool()); // matched by name only: shown as a guess

        e.install->splitMember(memberKey(app, int(Source::Snap)));
        QTRY_COMPARE_WITH_TIMEOUT(e.install->results().size(), 2, 10000);
        QCOMPARE(
            findApp(e.install->results(), QStringLiteral("New App")).value(QStringLiteral("members")).toList().size(),
            1);
        const Preferences reloaded(e.state.filePath(QStringLiteral("rc")));
        QVERIFY(!reloaded.matchOverrides().split.isEmpty());
        e.prefs->resetMatching();
    }

    void planThenInstallDoesExactlyWhatWasPreviewed()
    {
        Env e;
        e.entries = {native("soloapp", "Solo App", "One source only")};
        e.init(Executors::Direct, {{QStringLiteral("installedthing")}},
               {{QStringLiteral("soloapp"), QStringLiteral("1.0-1"), {QStringLiteral("libsolo")}},
                {QStringLiteral("libsolo")}});
        e.install->search(QStringLiteral("solo"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("Solo App"));
        const QString key = memberKey(app, int(Source::Native));
        QVERIFY(!key.isEmpty());

        // Nothing can be installed before a plan exists.
        QCOMPARE(e.install->install(key, false, false), 0);

        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));
        const QVariantMap plan = ready.first().at(2).toMap();
        QVERIFY2(plan.value(QStringLiteral("ok")).toBool(), qPrintable(plan.value(QStringLiteral("error")).toString()));
        QCOMPARE(plan.value(QStringLiteral("newCount")).toInt(), 2);
        QCOMPARE(plan.value(QStringLiteral("sourceName")).toString(), QStringLiteral("Native"));
        QCOMPARE(plan.value(QStringLiteral("sandbox")).toMap().value(QStringLiteral("level")).toString(),
                 QStringLiteral("none"));
        QVERIFY(plan.value(QStringLiteral("downloadBytes")).toLongLong() > 0);
        QCOMPARE(plan.value(QStringLiteral("deltaBytes")).toLongLong(), qint64(2 * 4096));
        QCOMPARE(plan.value(QStringLiteral("items")).toList().size(), 2);
        const QVariantMap graph = plan.value(QStringLiteral("graph")).toMap();
        QCOMPARE(graph.value(QStringLiteral("nodes")).toList().size(), 2);
        QCOMPARE(graph.value(QStringLiteral("edges")).toList().size(), 1); // soloapp -> libsolo
        QCOMPARE(e.install->cachedPlan(key).value(QStringLiteral("ok")), QVariant(true));

        // The plan graph can be drawn: new nodes are marked as added.
        e.install->showPlanGraph(key);
        auto *pg = qobject_cast<PlanGraphModel *>(e.install->planGraph());
        QTRY_COMPARE_WITH_TIMEOUT(pg->nodes().size(), 2, 10000);
        int added = 0;
        for (const QVariant &n : pg->nodes()) {
            added += n.toMap().value(QStringLiteral("added")).toBool();
        }
        QCOMPARE(added, 2);
        QCOMPARE(pg->edges().size(), 1);

        const int id = e.install->install(key, false, false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QVERIFY(e.root.installed(QStringLiteral("soloapp")) && e.root.installed(QStringLiteral("libsolo")));
        QCOMPARE(e.root.reason(QStringLiteral("soloapp")), 0);
        QCOMPARE(e.root.reason(QStringLiteral("libsolo")), 1);
        QVERIFY(e.queue.logOf(id).join(QLatin1Char('\n')).contains(QStringLiteral("installing")));
        // It is installed now, and the next search says so.
        e.inventory.reload();
        QSignalSpy reloaded(&e.inventory, &ItemListModel::graphChanged);
        QVERIFY(reloaded.wait(10000));
        e.install->search(QStringLiteral("solo"));
        QTRY_VERIFY_WITH_TIMEOUT(
            findApp(e.install->results(), QStringLiteral("Solo App")).value(QStringLiteral("installed")).toBool(),
            10000);
    }

    void aProblemWithThePlanIsShownNotHidden()
    {
        Env e;
        e.entries = {native("brokenapp", "Broken App", "Needs something that does not exist")};
        e.init(Executors::Direct, {{QStringLiteral("installedthing")}},
               {{QStringLiteral("brokenapp"), QStringLiteral("1.0-1"), {QStringLiteral("not-in-any-repo")}}});
        e.install->search(QStringLiteral("broken"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("Broken App"));
        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));
        const QVariantMap plan = ready.first().at(2).toMap();
        QVERIFY(!plan.value(QStringLiteral("ok")).toBool());
        QVERIFY2(plan.value(QStringLiteral("error")).toString().contains(QStringLiteral("not-in-any-repo")),
                 qPrintable(plan.value(QStringLiteral("error")).toString()));
        QCOMPARE(e.install->install(memberKey(app, int(Source::Native)), false, false), 0);
        QVERIFY(!e.root.installed(QStringLiteral("brokenapp")));
    }

    void switchSourceInstallsTheNewOneBeforeRemovingTheOldOne()
    {
        Env e;
        e.entries = {native("newtool", "New Tool", "Replacement")};
        e.init(Executors::Direct, {{QStringLiteral("oldtool")}}, {{QStringLiteral("newtool")}});
        e.install->search(QStringLiteral("new tool"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("New Tool"));
        const QString key = memberKey(app, int(Source::Native));
        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));

        const QString oldKey = ItemListModel::refKey({Source::Native, QStringLiteral("oldtool")});
        const QVariantMap removalPreview = e.install->previewSwitch(oldKey);
        QVERIFY(removalPreview.value(QStringLiteral("ok")).toBool());

        const int id = e.install->switchSource(key, oldKey, false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QTRY_VERIFY_WITH_TIMEOUT(!e.root.installed(QStringLiteral("oldtool")), 20000);
        QVERIFY(e.root.installed(QStringLiteral("newtool")));
    }

    void aSwitchThatCannotRemoveTheOldOneSaysSo()
    {
        Env e;
        e.entries = {native("newtool", "New Tool", "Replacement")};
        // oldtool is needed by another installed package, so it cannot go.
        ScratchRoot::Pkg needsOld;
        needsOld.name = QStringLiteral("needsold");
        needsOld.depends = {QStringLiteral("oldtool")};
        e.init(Executors::Direct, {{QStringLiteral("oldtool")}, needsOld}, {{QStringLiteral("newtool")}});
        e.install->search(QStringLiteral("new tool"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("New Tool"));
        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));

        QSignalSpy notices(e.install, &InstallController::notice);
        const int id =
            e.install->switchSource(memberKey(app, int(Source::Native)),
                                    ItemListModel::refKey({Source::Native, QStringLiteral("oldtool")}), false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Failed);
        QVERIFY(e.root.installed(QStringLiteral("newtool")));
        QVERIFY(e.root.installed(QStringLiteral("oldtool")));
        const QString log = e.queue.logOf(id).join(QLatin1Char('\n'));
        QVERIFY2(log.contains(QStringLiteral("needsold")), qPrintable(log));
        QVERIFY(log.contains(QStringLiteral("Step 2 of 2")));
        QVERIFY(!notices.isEmpty());
    }

    void aFailedInstallLeavesTheOldVersionInPlace()
    {
        Env e;
        e.entries = {native("newtool", "New Tool", "Replacement")};
        e.init(Executors::Direct, {{QStringLiteral("oldtool")}}, {{QStringLiteral("newtool")}});
        e.install->search(QStringLiteral("new tool"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("New Tool"));
        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));

        QFile lock(Alpm::lockFilePath(e.root.ctx)); // another package manager is busy: the install fails
        QVERIFY(lock.open(QIODevice::WriteOnly));
        lock.close();
        const int id =
            e.install->switchSource(memberKey(app, int(Source::Native)),
                                    ItemListModel::refKey({Source::Native, QStringLiteral("oldtool")}), false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Failed);
        QTest::qWait(300);
        QVERIFY(e.root.installed(QStringLiteral("oldtool"))); // never left with neither
        QVERIFY(!e.root.installed(QStringLiteral("newtool")));
    }

    // Cleanup's Preferred sources: many apps at once, the native ones in one pacman transaction, each old copy
    // removed after its replacement is in, and one that cannot be removed does not stop the others.
    void aBulkSwitchLeavesOutAnAppWhoseOldCopyCannotBeRemoved()
    {
        Env e;
        ScratchRoot::Pkg needsOld;
        needsOld.name = QStringLiteral("needsold");
        needsOld.depends = {QStringLiteral("olda")};
        e.init(Executors::Direct, {{QStringLiteral("olda")}, {QStringLiteral("oldb")}, needsOld},
               {{QStringLiteral("newa")}, {QStringLiteral("newb")}});
        const QVariantMap plan = planOf(e, {nativeSwitch("newa", "olda"), nativeSwitch("newb", "oldb")});
        QVERIFY2(plan.value(QStringLiteral("ok")).toBool(),
                 qPrintable(plan.value(QStringLiteral("nativeError")).toString()));
        QCOMPARE(plan.value(QStringLiteral("okCount")).toInt(), 1);
        QCOMPARE(plan.value(QStringLiteral("nativeCount")).toInt(), 1);
        const QVariantMap a = rowOf(plan, QStringLiteral("olda"));
        QVERIFY(!a.value(QStringLiteral("ok")).toBool()); // needsold still needs it: said before anything starts
        QVERIFY2(a.value(QStringLiteral("error")).toString().contains(QStringLiteral("cannot be removed")),
                 qPrintable(a.value(QStringLiteral("error")).toString()));
        QVERIFY(plan.value(QStringLiteral("commands")).toStringList().first().endsWith(QStringLiteral("-- newb")));

        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        QCOMPARE(e.install->queueSwitches(false), 0); // a plan is used once
        waitJob(e.queue, id, JobQueue::Succeeded);
        QVERIFY(e.root.installed(QStringLiteral("newb")));
        QTRY_VERIFY_WITH_TIMEOUT(!e.root.installed(QStringLiteral("oldb")), 20000);
        QVERIFY(!e.root.installed(QStringLiteral("newa"))); // not installed beside a copy that would have stayed
        QVERIFY(e.root.installed(QStringLiteral("olda")));
    }

    void aBulkSwitchWhoseInstallFailsKeepsEveryOldCopy()
    {
        Env e;
        e.init(Executors::Direct, {{QStringLiteral("olda")}}, {{QStringLiteral("newa")}});
        CatalogEntry t;
        t.ref = {Source::Native, QStringLiteral("newa")};
        t.name = QStringLiteral("newa");
        bool done = false;
        e.install->planSwitches({{t, ItemListModel::refKey({Source::Native, QStringLiteral("olda")}),
                                  QStringLiteral("olda"), Source::Snap}},
                                [&](const QVariantMap &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        QFile lock(Alpm::lockFilePath(e.root.ctx)); // another package manager is busy: the install fails
        QVERIFY(lock.open(QIODevice::WriteOnly));
        lock.close();
        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Failed);
        QTest::qWait(300);
        QVERIFY(e.root.installed(QStringLiteral("olda"))); // never left with neither
        QVERIFY(!e.root.installed(QStringLiteral("newa")));
        QVERIFY(e.queue.logOf(id).join(QLatin1Char('\n')).contains(QStringLiteral("Kept the old olda")));
    }

    // No file lists: the clash shows up only when pacman tries, and then only that app is left as it was.
    void aFileInTheWayOfOneAppDoesNotStopTheOthers()
    {
        Env e;
        e.init(Executors::Direct, {{QStringLiteral("olda")}, {QStringLiteral("oldb")}},
               {{QStringLiteral("newa")}, {QStringLiteral("newb")}});
        stray(e.root, QStringLiteral("usr/bin/newa"));
        const QVariantMap plan = planOf(e, {nativeSwitch("newa", "olda"), nativeSwitch("newb", "oldb")});
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        QVERIFY(!plan.value(QStringLiteral("filesChecked")).toBool()); // said plainly in the review
        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Failed);
        QVERIFY(e.root.installed(QStringLiteral("newb")));
        QTRY_VERIFY_WITH_TIMEOUT(!e.root.installed(QStringLiteral("oldb")), 20000);
        QVERIFY(!e.root.installed(QStringLiteral("newa")));
        QVERIFY(e.root.installed(QStringLiteral("olda"))); // never left with neither
        const QString log = e.queue.logOf(id).join(QLatin1Char('\n'));
        QVERIFY2(log.contains(QStringLiteral("usr/bin/newa exists in filesystem")), qPrintable(log));
        QVERIFY(log.contains(QStringLiteral("Kept the old olda")));
    }

    // With the file lists, the review finds the file first: the app is left out until the user agrees to move it.
    void filesInTheWayAreShownAndMovedOnlyWhenTheUserAgrees()
    {
        Env e;
        e.init(Executors::Direct, {{QStringLiteral("olda")}, {QStringLiteral("oldb")}},
               {{QStringLiteral("newa")}, {QStringLiteral("newb")}});
        QVERIFY(QFile::copy(e.root.dir.path() + QStringLiteral("/repo-testrepo/testrepo.files.tar.gz"),
                            e.root.ctx.dbPath + QStringLiteral("/sync/testrepo.files")));
        stray(e.root, QStringLiteral("usr/bin/newa"));

        QVariantMap plan = planOf(e, {nativeSwitch("newa", "olda"), nativeSwitch("newb", "oldb")});
        QVERIFY(plan.value(QStringLiteral("filesChecked")).toBool());
        QVariantMap a = rowOf(plan, QStringLiteral("olda"));
        QVERIFY(!a.value(QStringLiteral("ok")).toBool());
        QVERIFY(a.value(QStringLiteral("canSetAside")).toBool());
        QCOMPARE(a.value(QStringLiteral("files")).toList().first().toMap().value(QStringLiteral("path")).toString(),
                 QStringLiteral("/usr/bin/newa"));
        QVERIFY(rowOf(plan, QStringLiteral("oldb")).value(QStringLiteral("ok")).toBool()); // planned without it
        QCOMPARE(plan.value(QStringLiteral("nativeCount")).toInt(), 1);

        plan = planOf(e, {nativeSwitch("newa", "olda", true), nativeSwitch("newb", "oldb")});
        a = rowOf(plan, QStringLiteral("olda"));
        QVERIFY2(a.value(QStringLiteral("ok")).toBool(), qPrintable(a.value(QStringLiteral("error")).toString()));
        QVERIFY(a.value(QStringLiteral("setAside")).toBool());
        QCOMPARE(plan.value(QStringLiteral("setAsideCount")).toInt(), 1);
        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QVERIFY(e.root.installed(QStringLiteral("newa")));
        QVERIFY(e.root.installed(QStringLiteral("newb")));
        QTRY_VERIFY_WITH_TIMEOUT(!e.root.installed(QStringLiteral("olda")), 20000);
        QStringList kept;
        QDirIterator it(Alpm::setAsideFolder(e.root.ctx), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            kept << it.next();
        }
        QCOMPARE(kept.size(), 1);
        QVERIFY(kept.first().endsWith(QStringLiteral("/usr/bin/newa")));
    }

    // Both copies installed already: only the old one goes.
    void aLeftoverCopyIsOnlyRemoved()
    {
        Env e;
        e.init(Executors::Direct, {{QStringLiteral("olda")}, {QStringLiteral("newa")}}, {{QStringLiteral("unused")}});
        InstallController::SwitchRequest r = nativeSwitch("newa", "olda");
        r.leftover = true;
        const QVariantMap plan = planOf(e, {r});
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        QCOMPARE(plan.value(QStringLiteral("nativeCount")).toInt(), 0); // nothing to install
        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QTRY_VERIFY_WITH_TIMEOUT(!e.root.installed(QStringLiteral("olda")), 20000);
        QVERIFY(e.root.installed(QStringLiteral("newa")));
    }

    // Switching away from an AppImage removes the AppImage, as the AppImages page would.
    void switchingAwayFromAnAppImageRemovesIt()
    {
        QTemporaryDir apps;
        const QString image = fixtures::buildAppImage(m_dir.path(), apps.path(), QStringLiteral("Tool-1.0.AppImage"),
                                                      QStringLiteral("Tool"));
        QVERIFY(QFile::exists(image));
        Env e;
        e.appImageDir = apps.path();
        e.init(Executors::Direct, {{QStringLiteral("unused")}}, {{QStringLiteral("tool")}});
        QString key;
        const auto graph = e.inventory.graph();
        for (int n = 0; n < graph->nodeCount(); ++n) {
            if (graph->item(n).ref.source == Source::AppImage) {
                key = ItemListModel::refKey(graph->item(n).ref);
            }
        }
        QVERIFY(!key.isEmpty());
        QVERIFY(e.removal->switchPreview(key).value(QStringLiteral("ok")).toBool());
        CatalogEntry t;
        t.ref = {Source::Native, QStringLiteral("tool")};
        t.name = QStringLiteral("tool");
        InstallController::SwitchRequest r{t, key, QStringLiteral("Tool"), Source::AppImage};
        const QVariantMap plan = planOf(e, {r});
        QVERIFY2(plan.value(QStringLiteral("ok")).toBool(),
                 qPrintable(rowOf(plan, QStringLiteral("Tool")).value(QStringLiteral("error")).toString()));
        const int id = e.install->queueSwitches(false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QVERIFY(e.root.installed(QStringLiteral("tool")));
        QVERIFY(!QFile::exists(image));
    }

    void classicSnapsNeedExplicitConsent()
    {
        QTemporaryDir sockDir;
        const QString sock = sockDir.filePath(QStringLiteral("snapd.socket"));
        fakes::FakeSnapd snapd(sock);
        snapd.script[QStringLiteral("GET /v2/find?name=code")] = {
            {200, "{\"result\":[{\"name\":\"code\",\"title\":\"Code\",\"base\":\"core20\",\"confinement\":\"classic\","
                  "\"download-size\":500,\"channel\":\"stable\"}]}"}};
        snapd.script[QStringLiteral("GET /v2/snaps")] = {{200, "{\"result\":[{\"name\":\"core20\"}]}"}};

        Env e;
        CatalogEntry snap;
        snap.ref = {Source::Snap, QStringLiteral("code")};
        snap.name = QStringLiteral("Code");
        snap.confinement = QStringLiteral("classic");
        e.entries = {snap};
        e.init(Executors::DryRun, {{QStringLiteral("installedthing")}}, {{QStringLiteral("unused")}});
        e.install->setSnapSocket(sock);
        e.install->search(QStringLiteral("code"));
        QTRY_VERIFY_WITH_TIMEOUT(!e.install->results().isEmpty(), 10000);
        const QVariantMap app = findApp(e.install->results(), QStringLiteral("Code"));
        const QString key = memberKey(app, int(Source::Snap));
        QSignalSpy ready(e.install, &InstallController::planReady);
        e.install->planApp(app.value(QStringLiteral("key")).toString());
        QVERIFY(ready.wait(20000));
        const QVariantMap plan = ready.first().at(2).toMap();
        QVERIFY2(plan.value(QStringLiteral("ok")).toBool(), qPrintable(plan.value(QStringLiteral("error")).toString()));
        QCOMPARE(plan.value(QStringLiteral("sandbox")).toMap().value(QStringLiteral("level")).toString(),
                 QStringLiteral("none"));
        QVERIFY(plan.value(QStringLiteral("classic")).toBool());

        QCOMPARE(e.install->install(key, false, false), 0); // refused without consent
        const int id = e.install->install(key, true, false);
        QVERIFY(id > 0);
        waitJob(e.queue, id, JobQueue::Succeeded);
        QVERIFY(e.queue.logOf(id).join(QLatin1Char('\n')).contains(QStringLiteral("snap install --classic code")));
    }

    void preferencesAreValidatedAndPersisted()
    {
        QTemporaryDir d;
        const QString file = d.filePath(QStringLiteral("rc"));
        {
            Preferences p(file);
            QCOMPARE(p.sourceOrder(), Preferences::allSourceNames());
            QVERIFY(!p.appImageHub()); // unverified catalogue: opt in
            QVERIFY(p.allowSnapStore());
            p.setSourceOrder({QStringLiteral("Snap"), QStringLiteral("nonsense"), QStringLiteral("Snap")});
            QCOMPARE(p.sourceOrder().first(), QStringLiteral("Snap"));
            QCOMPARE(p.sourceOrder().size(), 4); // nothing lost, nothing invented, no duplicates
            p.setEnabledSources({QStringLiteral("Native"), QStringLiteral("Flatpak")});
            p.setAppImageHub(true);
            p.setRefreshPolicy(QStringLiteral("nonsense"));
            QCOMPARE(p.refreshPolicy(), QStringLiteral("daily"));
            p.setRefreshPolicy(QStringLiteral("manual"));
        }
        const Preferences q(file);
        QCOMPARE(q.sourceOrder().first(), QStringLiteral("Snap"));
        QCOMPARE(q.enabledSources(), (QStringList{QStringLiteral("Native"), QStringLiteral("Flatpak")}));
        QVERIFY(q.appImageHub());
        QCOMPARE(q.refreshPolicy(), QStringLiteral("manual"));
        const quint32 mask = q.sourceMask();
        QVERIFY(mask & (1u << int(Source::Native)));
        QVERIFY(!(mask & (1u << int(Source::Aur)))); // the AUR is its own opt-in, even with pacman on
        QVERIFY(mask & (1u << int(Source::Flatpak)));
        QVERIFY(!(mask & (1u << int(Source::Snap))));
        Preferences withAur(file);
        QVERIFY(!withAur.includeAur());
        withAur.setIncludeAur(true);
        QVERIFY(withAur.sourceMask() & (1u << int(Source::Aur)));
        QVERIFY(Preferences(file).includeAur()); // and it persists
        QVERIFY(!(mask & (1u << int(Source::AppImage))));
    }

    void communityAppImagesAreDownloadedCheckedAndImportedNeverRun()
    {
        QCOMPARE(HubInstallJob::pickAsset(
                     {QStringLiteral("Tool-1.0-aarch64.AppImage"), QStringLiteral("Tool-1.0-x86_64.AppImage"),
                      QStringLiteral("Tool-1.0-x86_64.AppImage.zsync"), QStringLiteral("Tool.exe")}),
                 QStringLiteral("Tool-1.0-x86_64.AppImage"));
        QCOMPARE(HubInstallJob::pickAsset({QStringLiteral("Tool.AppImage")}),
                 QStringLiteral("Tool.AppImage")); // no arch in the name: take it
        QCOMPARE(HubInstallJob::pickAsset({QStringLiteral("Tool-arm64.AppImage"), QStringLiteral("Tool.dmg")}),
                 QString());

        if (QStandardPaths::findExecutable(QStringLiteral("mksquashfs")).isEmpty()) {
            QSKIP("squashfs-tools not installed");
        }
        fakes::FakeServer srv;
        const QString built = fixtures::buildAppImage(m_dir.path(), m_dir.path() + QStringLiteral("/served"),
                                                      QStringLiteral("served.AppImage"), QStringLiteral("Hub Tool"),
                                                      QStringLiteral("1.0"), "payload");
        QFile bf(built);
        QVERIFY(bf.open(QIODevice::ReadOnly));
        const QByteArray bytes = bf.readAll();

        QJsonObject rel;
        QJsonArray assets;
        auto asset = [&](const QString &name, const QString &path) {
            QJsonObject a;
            a[QStringLiteral("name")] = name;
            a[QStringLiteral("browser_download_url")] = QString(srv.base() + path);
            assets.append(a);
        };
        asset(QStringLiteral("HubTool-1.0-aarch64.AppImage"), QStringLiteral("/dl/arm"));
        asset(QStringLiteral("HubTool-1.0-x86_64.AppImage"), QStringLiteral("/dl/x86"));
        rel[QStringLiteral("assets")] = assets;
        srv.routes[QStringLiteral("/repos/someone/hubtool/releases/latest")] = {200, "application/json",
                                                                                QJsonDocument(rel).toJson()};
        srv.routes[QStringLiteral("/dl/x86")] = {200, "application/octet-stream", bytes};

        const AppImagePaths paths = AppImagePaths::sandbox(m_dir.path() + QStringLiteral("/hub"));
        HubInstallJob job(paths, QStringLiteral("someone/hubtool"), QStringLiteral("Hub Tool"), true);
        job.setApiBase(srv.base());
        QStringList log;
        connect(&job, &Job::logLine, this, [&](const QString &l) { log << l; });
        QSignalSpy finished(&job, &Job::finished);
        job.start();
        QVERIFY(finished.wait(20000));
        QVERIFY2(finished.first().first().toBool(), qPrintable(job.summary()));
        const QString joined = log.join(QLatin1Char('\n'));
        QVERIFY(joined.contains(QStringLiteral("unverified")));
        QVERIFY(joined.contains(QStringLiteral("SHA-256")));
        const QString landed = paths.library + QStringLiteral("/HubTool-1.0-x86_64.AppImage");
        QVERIFY(QFile::exists(landed));
        QVERIFY(QFileInfo(landed).isExecutable());
        QVERIFY(AppImageManager(paths).state(landed).inMenu);
        QVERIFY(QDir(paths.updateDir()).entryList(QDir::Files).isEmpty()); // no .part left behind
        QVERIFY(srv.requested.contains(QStringLiteral("GET /dl/x86")) &&
                !srv.requested.contains(QStringLiteral("GET /dl/arm")));
    }

    void aCommunityDownloadThatIsNotAnAppImageIsRejected()
    {
        fakes::FakeServer srv;
        QJsonObject rel, a;
        a[QStringLiteral("name")] = QStringLiteral("Fake-x86_64.AppImage");
        a[QStringLiteral("browser_download_url")] = QString(srv.base() + QStringLiteral("/dl/fake"));
        rel[QStringLiteral("assets")] = QJsonArray{a};
        srv.routes[QStringLiteral("/repos/someone/fake/releases/latest")] = {200, "application/json",
                                                                             QJsonDocument(rel).toJson()};
        srv.routes[QStringLiteral("/dl/fake")] = {200, "text/html", "<html>not an appimage</html>"};
        const AppImagePaths paths = AppImagePaths::sandbox(m_dir.path() + QStringLiteral("/hub2"));
        HubInstallJob job(paths, QStringLiteral("someone/fake"), QStringLiteral("Fake"), false);
        job.setApiBase(srv.base());
        QSignalSpy finished(&job, &Job::finished);
        job.start();
        QVERIFY(finished.wait(20000));
        QVERIFY(!finished.first().first().toBool());
        QVERIFY(QDir(paths.library).entryList(QDir::Files).isEmpty());
        QVERIFY(QDir(paths.updateDir()).entryList(QDir::Files).isEmpty());

        // No GitHub project, no download.
        HubInstallJob bad(paths, QStringLiteral("not a repo"), QStringLiteral("Bad"), false);
        QSignalSpy badDone(&bad, &Job::finished);
        bad.start();
        QVERIFY(badDone.wait(5000));
        QVERIFY(!badDone.first().first().toBool());
    }
};

QTEST_GUILESS_MAIN(InstallTest)
#include "tst_install.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/containers/ContainerBackend.h"
#include "containers/ContainerEngine.h"
#include "containers/ContainerJobs.h"
#include "graph/SystemGraph.h"
#include "model/ContainerController.h"
#include "model/RemovalController.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
const char *kImages = R"([
 {"Id":"aaaaaaaaaaaa1111111111111111111111111111111111111111111111111111","Names":["localhost/synapse-panel:dev-0.1.0"],
  "Size":1109637993,"Containers":0,"Created":1793880973},
 {"Id":"bbbbbbbbbbbb2222222222222222222222222222222222222222222222222222","Names":null,"Dangling":true,
  "Size":1173922442,"Containers":0,"Created":1793880950},
 {"Id":"cccccccccccc3333333333333333333333333333333333333333333333333333","Names":["docker.io/valkey/valkey:9.1","docker.io/valkey/valkey:latest"],
  "Size":117000000,"Containers":1,"Created":1791759000},
 {"Id":"dddddddddddd4444444444444444444444444444444444444444444444444444","Dangling":true,
  "Size":1000,"Containers":1,"Created":1791759001}])";
const char *kContainers = R"([
 {"Id":"1111aaaaaaaa1111111111111111111111111111111111111111111111111111","Names":["magtonis-valkey"],
  "Image":"docker.io/valkey/valkey:9.1","ImageID":"cccccccccccc3333333333333333333333333333333333333333333333333333",
  "State":"exited","Status":"Exited (0) 5 weeks ago","Labels":{"io.podman.compose.project":"magtonis"},
  "Size":{"rootFsSize":117786226,"rwSize":11466},"Created":1791759584},
 {"Id":"2222bbbbbbbb2222222222222222222222222222222222222222222222222222","Names":["web"],
  "Image":"docker.io/valkey/valkey:9.1","ImageID":"cccccccccccc3333333333333333333333333333333333333333333333333333",
  "State":"running","Status":"Up 2 hours","Labels":{},"Size":{"rootFsSize":1,"rwSize":500},"Created":1791759999}])";

class EmptyBackend : public Backend
{
  public:
    Source source() const override { return Source::Native; }
    QFuture<Inventory> loadInstalled() override { return QtFuture::makeReadyValueFuture(Inventory{}); }
    QFuture<QList<CatalogEntry>> loadCatalog() override
    {
        return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
    }
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &) override
    {
        return QtFuture::makeReadyValueFuture(InstallPlan{});
    }
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &, RemoveMode) override
    {
        return QtFuture::makeReadyValueFuture(InstallPlan{});
    }
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> & = {}) override
    {
        return QtFuture::makeReadyValueFuture(InstallPlan{});
    }
    Job *execute(const InstallPlan &) override { return nullptr; }
};

// A fake engine: answers from a table, records what it was asked, and keeps the volume folder it points at.
struct Fake {
    QTemporaryDir dir;
    QList<QStringList> calls;
    QString removeError;      // when set, the rm commands fail with this on stderr
    QStringList usersOfImage; // answers to containersUsingImage
    QStringList usersOfVolume;
    QString state = QStringLiteral("exited");
    QByteArray imageNames = "[]"; // answer to `image inspect --format {{json .RepoTags}}`

    ContainerEngine engine()
    {
        const QString mount = dir.filePath(QStringLiteral("vol/_data"));
        QDir().mkpath(mount);
        QFile f(mount + QStringLiteral("/data.bin"));
        f.open(QIODevice::WriteOnly);
        f.write(QByteArray(4096, 'v'));
        QDir().mkpath(dir.filePath(QStringLiteral("anon/_data")));
        QJsonArray list;
        list.append(QJsonObject{{QStringLiteral("Name"), QStringLiteral("magtonis_valkey-data")},
                                {QStringLiteral("Mountpoint"), mount},
                                {QStringLiteral("Labels"), QJsonObject{{QStringLiteral("io.podman.compose.project"),
                                                                        QStringLiteral("magtonis")}}}});
        // A volume a container made for itself: named by a hash.
        list.append(QJsonObject{{QStringLiteral("Name"), QString(64, QLatin1Char('a'))},
                                {QStringLiteral("Mountpoint"), dir.filePath(QStringLiteral("anon/_data"))}});
        const QByteArray volumes = QJsonDocument(list).toJson();
        return ContainerEngine(
            QStringLiteral("podman"), [this, volumes](const QStringList &args, bool *ok, QByteArray *err) {
                calls << args;
                *ok = true;
                if (args.value(0) == QLatin1String("image") && args.value(1) == QLatin1String("inspect")) {
                    return imageNames;
                }
                if (args.value(0) == QLatin1String("images")) {
                    return QByteArray(kImages);
                }
                if (args.value(0) == QLatin1String("ps") && args.contains(QStringLiteral("--size"))) {
                    return QByteArray(kContainers);
                }
                if (args.value(0) == QLatin1String("volume") && args.value(1) == QLatin1String("ls")) {
                    return volumes;
                }
                if (args.value(0) == QLatin1String("ps")) { // --filter ancestor=... / volume=...
                    const bool forImage = args.filter(QStringLiteral("ancestor=")).size() > 0;
                    return (forImage ? usersOfImage : usersOfVolume).join(QLatin1Char('\n')).toUtf8();
                }
                if (args.value(0) == QLatin1String("inspect")) {
                    return state.toUtf8();
                }
                if (!removeError.isEmpty() &&
                    (args.value(0) == QLatin1String("rmi") || args.value(0) == QLatin1String("rm") ||
                     args.value(0) == QLatin1String("volume"))) {
                    *ok = false;
                    if (err) {
                        *err = removeError.toUtf8();
                    }
                }
                return QByteArray();
            });
    }
};
} // namespace

class ContainersTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void theEnginesOutputIsParsedIntoImagesContainersAndVolumes()
    {
        const auto images = ContainerEngine::parseImages(kImages);
        QCOMPARE(images.size(), 4);
        QVERIFY(!images.at(0).dangling);
        QCOMPARE(images.at(0).name, QStringLiteral("localhost/synapse-panel:dev-0.1.0"));
        QCOMPARE(images.at(0).size, qint64(1109637993));
        QVERIFY(images.at(1).dangling); // no names
        QCOMPARE(images.at(2).otherNames, QStringList{QStringLiteral("docker.io/valkey/valkey:latest")});
        QCOMPARE(images.at(2).usedBy, 1);

        const auto containers = ContainerEngine::parseContainers(kContainers);
        QCOMPARE(containers.size(), 2);
        QCOMPARE(containers.at(0).name, QStringLiteral("magtonis-valkey"));
        QCOMPARE(containers.at(0).project, QStringLiteral("magtonis"));
        QCOMPARE(containers.at(0).size, qint64(11466)); // its own writable layer, not the image underneath

        QCOMPARE(ContainerEngine::parseImages("not json").size(), 0); // junk does not crash
        QCOMPARE(ContainerEngine::parseContainers("").size(), 0);
    }

    void dockerOutputIsParsedAndScannedThroughItsInspectCommands()
    {
        const QByteArray img = R"([{"Id":"sha256:aaaa1111","RepoTags":["nginx:latest","nginx:1"],"Size":150000000,
            "Created":"2026-01-02T03:04:05.000000000Z"},
            {"Id":"sha256:bbbb2222","RepoTags":[],"Size":1000,"Created":"2026-01-01T00:00:00Z"}])";
        const auto images = ContainerEngine::parseDockerImages(img);
        QCOMPARE(images.size(), 2);
        QCOMPARE(images.at(0).id, QStringLiteral("aaaa1111")); // "sha256:" is dropped
        QCOMPARE(images.at(0).name, QStringLiteral("nginx:latest"));
        QCOMPARE(images.at(0).otherNames, QStringList{QStringLiteral("nginx:1")});
        QVERIFY(images.at(0).created > 0);
        QVERIFY(images.at(1).dangling);

        const QByteArray ctr = R"([{"Id":"cccc3333","Name":"/web","Image":"sha256:aaaa1111","SizeRw":2048,
            "State":{"Status":"running"},"Config":{"Image":"nginx:latest",
            "Labels":{"com.docker.compose.project":"site"}}}])";
        const auto containers = ContainerEngine::parseDockerContainers(ctr);
        QCOMPARE(containers.size(), 1);
        QCOMPARE(containers.at(0).name, QStringLiteral("web"));
        QCOMPARE(containers.at(0).imageId, QStringLiteral("aaaa1111"));
        QCOMPARE(containers.at(0).state, QStringLiteral("running"));
        QCOMPARE(containers.at(0).project, QStringLiteral("site"));
        QCOMPARE(containers.at(0).size, qint64(2048));
        QCOMPARE(ContainerEngine::parseDockerImages("junk").size(), 0);

        QCOMPARE(ContainerEngine::parseSize(QStringLiteral("1.5GB")), qint64(1500000000));
        QCOMPARE(ContainerEngine::parseSize(QStringLiteral("512kB")), qint64(512000));
        QCOMPARE(ContainerEngine::parseSize(QStringLiteral("0B")), qint64(0));
        const auto sizes = ContainerEngine::parseDockerVolumeSizes(R"({"Volumes":[{"Name":"data","Size":"2MB"}]})");
        QCOMPARE(sizes.value(QStringLiteral("data")), qint64(2000000));

        // A whole scan, answered by a fake docker: ids first, then one inspect per kind.
        const ContainerEngine e(QStringLiteral("docker"), [&](const QStringList &a, bool *ok, QByteArray *) {
            *ok = true;
            if (a.value(0) == QLatin1String("images")) {
                return QByteArray("sha256:aaaa1111\nsha256:bbbb2222\nsha256:aaaa1111\n");
            }
            if (a.value(0) == QLatin1String("image") && a.value(1) == QLatin1String("inspect")) {
                return img;
            }
            if (a.value(0) == QLatin1String("ps")) {
                return QByteArray("cccc3333\n");
            }
            if (a.value(0) == QLatin1String("container") && a.value(1) == QLatin1String("inspect")) {
                return ctr;
            }
            if (a.value(0) == QLatin1String("volume") && a.value(1) == QLatin1String("ls")) {
                return QByteArray("data\n");
            }
            if (a.value(0) == QLatin1String("volume") && a.value(1) == QLatin1String("inspect")) {
                return QByteArray(R"([{"Name":"data","Mountpoint":"/nonexistent/root-only"}])");
            }
            if (a.value(0) == QLatin1String("system")) {
                return QByteArray(R"({"Volumes":[{"Name":"data","Size":"2MB"}]})");
            }
            return QByteArray();
        });
        QVERIFY(e.isDocker());
        QCOMPARE(e.displayName(), QStringLiteral("Docker"));
        const auto all = e.scan();
        QCOMPARE(all.size(), 4);
        QCOMPARE(all.at(0).usedBy, 1); // the container's image
        QCOMPARE(all.at(1).usedBy, 0);
        QCOMPARE(all.at(3).size, qint64(2000000)); // the daemon's count, since the folder is root's

        // Both engines side by side keep their items apart by the prefix of the id.
        ContainerBackend backend(QList<ContainerEngine>{e});
        const Inventory inv = backend.readInventory();
        QVERIFY(!inv.items.isEmpty());
        QVERIFY(inv.items.first().ref.id.startsWith(QStringLiteral("docker:image:")));
        QCOMPARE(inv.items.first().origin, QStringLiteral("Docker"));
        QCOMPARE(e.removeCommandLine(ContainerObject::Image, {QStringLiteral("aaaa1111")}),
                 QStringLiteral("docker rmi aaaa1111"));
    }

    void removeCommandsNeverForce()
    {
        const ContainerEngine e = ContainerEngine::podman();
        QCOMPARE(e.removeArgs(ContainerObject::Image, {QStringLiteral("a")}),
                 (QStringList{QStringLiteral("rmi"), QStringLiteral("a")}));
        QCOMPARE(e.removeArgs(ContainerObject::Container, {QStringLiteral("a")}),
                 (QStringList{QStringLiteral("rm"), QStringLiteral("a")}));
        QCOMPARE(e.removeArgs(ContainerObject::Volume, {QStringLiteral("v")}),
                 (QStringList{QStringLiteral("volume"), QStringLiteral("rm"), QStringLiteral("v")}));
        for (auto t : {ContainerObject::Image, ContainerObject::Container, ContainerObject::Volume}) {
            QVERIFY(!e.removeArgs(t, {QStringLiteral("x")}).contains(QStringLiteral("--force")));
            QVERIFY(!e.removeArgs(t, {QStringLiteral("x")}).contains(QStringLiteral("-f")));
        }
        // The command shown to the person uses short ids.
        QCOMPARE(e.removeCommandLine(ContainerObject::Image, {QString(64, QLatin1Char('a'))}),
                 QStringLiteral("podman rmi aaaaaaaaaaaa"));
    }

    void theInventoryHoldsEverythingWithItsSpace()
    {
        Fake f;
        ContainerBackend backend(f.engine());
        // `available()` looks for the real program; the fake engine is asked through its runner regardless.
        const Inventory inv = backend.readInventory();
        if (inv.items.isEmpty()) {
            QSKIP("podman is not installed here, so the backend reports nothing");
        }
        auto find = [&](const QString &name) -> const Item * {
            for (const Item &i : inv.items) {
                if (i.name == name) {
                    return &i;
                }
            }
            return nullptr;
        };
        const Item *panel = find(QStringLiteral("synapse-panel"));
        QVERIFY(panel);
        QCOMPARE(panel->version, QStringLiteral("dev-0.1.0"));
        QCOMPARE(panel->installedSize, qint64(1109637993));
        QCOMPARE(panel->ref.source, Source::Container);
        QCOMPARE(panel->origin, QStringLiteral("Podman"));
        QVERIFY(panel->summary.contains(QStringLiteral("not used by any container")));
        const Item *junk = find(QStringLiteral("Untagged image bbbbbbbbbbbb"));
        QVERIFY(junk);
        QVERIFY(junk->summary.contains(QStringLiteral("left over from a rebuild")));
        const Item *vol = find(QStringLiteral("magtonis_valkey-data"));
        QVERIFY(vol);
        QCOMPARE(vol->installedSize, qint64(4096)); // measured from its folder
        QCOMPARE(vol->category, QStringLiteral("Container volumes"));
        const Item *box = find(QStringLiteral("magtonis-valkey"));
        QVERIFY(box);
        QCOMPARE(box->version, QStringLiteral("exited"));
        QVERIFY(box->summary.contains(QStringLiteral("compose project magtonis")));
        // A volume a container made for itself is named by a hash; it is shown by a readable name instead.
        const Item *anon = find(QStringLiteral("Unnamed volume aaaaaaaaaaaa"));
        QVERIFY(anon);
        QVERIFY(anon->summary.contains(QStringLiteral("no name of its own")));

        // A container needs its image, so the graph can say why the image is there; and none of it is an orphan.
        QVERIFY(!inv.edges.isEmpty());
        const SystemGraph g = SystemGraph::build(inv);
        QVERIFY(g.orphans().isEmpty());

        const auto id = ContainerBackend::parseItemId(vol->ref.id);
        QCOMPARE(id.engine, QStringLiteral("podman"));
        QCOMPARE(id.kind, QStringLiteral("volume"));
        QCOMPARE(id.id, QStringLiteral("magtonis_valkey-data"));
    }

    void removingAnImageInUseIsRefusedBeforeAnythingRuns()
    {
        Fake f;
        f.usersOfImage = {QStringLiteral("web")};
        // The controller reads names and sizes from the inventory, so give it one.
        ContainerBackend backend(f.engine());
        ItemListModel inventory;
        inventory.setBackend(&backend);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        if (!(loaded.count() > 0 || loaded.wait(10000)) || inventory.count() == 0) {
            QSKIP("podman is not installed here");
        }
        JobQueue queue;
        ContainerController c(&inventory, &queue, Executors(Executors::DryRun), f.engine());
        QString imageKey;
        for (int r = 0; r < inventory.rowCount(); ++r) {
            const QString k = inventory.index(r).data(ItemListModel::RefKeyRole).toString();
            if (inventory.details(k).value(QStringLiteral("containerKind")).toString() == QLatin1String("image") &&
                inventory.details(k).value(QStringLiteral("name")).toString() == QLatin1String("synapse-panel")) {
                imageKey = k;
            }
        }
        QVERIFY(!imageKey.isEmpty());
        const QVariantMap p = c.preview(imageKey);
        QVERIFY(p.value(QStringLiteral("blocked")).toBool());
        QVERIFY(p.value(QStringLiteral("blockers")).toStringList().first().contains(QStringLiteral("web")));
        QSignalSpy notices(&c, &ContainerController::notice);
        QCOMPARE(c.remove(imageKey), 0);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(queue.rowCount(), 0); // nothing was queued

        // The detail page asks on a worker thread, and gets the same answer.
        QSignalSpy previewed(&c, &ContainerController::previewLoaded);
        c.loadPreview(imageKey);
        QVERIFY(previewed.wait(10000));
        QCOMPARE(previewed.first().at(0).toString(), imageKey);
        QVERIFY(previewed.first().at(1).toMap().value(QStringLiteral("blocked")).toBool());

        // Free of users: allowed, a dry run only records the command, and nothing is ever forced.
        f.usersOfImage = {};
        const QVariantMap ok = c.preview(imageKey);
        QVERIFY(!ok.value(QStringLiteral("blocked")).toBool());
        QVERIFY(ok.value(QStringLiteral("command")).toString().startsWith(QStringLiteral("podman rmi ")));
        const int id = c.remove(imageKey);
        QVERIFY(id > 0);
        QTRY_COMPARE(queue.stateOf(id), JobQueue::Succeeded);
        for (const QStringList &call : f.calls) {
            QVERIFY(call.value(0) != QLatin1String("rmi")); // a dry run never reaches the engine
        }
    }

    void anImageWithSeveralNamesIsRemovedByAllOfThem()
    {
        Fake f;
        f.imageNames = R"(["app:1","app:latest"])";
        ContainerBackend backend(f.engine());
        ItemListModel inventory;
        inventory.setBackend(&backend);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        if (!(loaded.count() > 0 || loaded.wait(10000)) || inventory.count() == 0) {
            QSKIP("podman is not installed here");
        }
        JobQueue queue;
        ContainerController c(&inventory, &queue, Executors(Executors::DryRun), f.engine());
        QString key;
        for (int r = 0; r < inventory.rowCount(); ++r) {
            const QString k = inventory.index(r).data(ItemListModel::RefKeyRole).toString();
            if (inventory.details(k).value(QStringLiteral("containerKind")).toString() == QLatin1String("image")) {
                key = k;
                break;
            }
        }
        QVERIFY(!key.isEmpty());
        const QVariantMap p = c.preview(key);
        // By its id the engine would refuse ("referenced in multiple repositories"), so it goes by its names.
        QCOMPARE(p.value(QStringLiteral("command")).toString(), QStringLiteral("podman rmi app:1 app:latest"));
        QVERIFY(p.value(QStringLiteral("body")).toString().contains(QStringLiteral("2 names")));
    }

    void aRunningContainerMustBeStoppedAndAVolumeWarnsAboutItsData()
    {
        Fake f;
        f.state = QStringLiteral("running");
        ContainerBackend backend(f.engine());
        ItemListModel inventory;
        inventory.setBackend(&backend);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        if (!(loaded.count() > 0 || loaded.wait(10000)) || inventory.count() == 0) {
            QSKIP("podman is not installed here");
        }
        JobQueue queue;
        ContainerController c(&inventory, &queue, Executors(Executors::DryRun), f.engine());
        QString containerKey, volumeKey;
        for (int r = 0; r < inventory.rowCount(); ++r) {
            const QString k = inventory.index(r).data(ItemListModel::RefKeyRole).toString();
            const QString kind = inventory.details(k).value(QStringLiteral("containerKind")).toString();
            if (kind == QLatin1String("container")) {
                containerKey = k;
            } else if (kind == QLatin1String("volume")) {
                volumeKey = k;
            }
        }
        const QVariantMap running = c.preview(containerKey);
        QVERIFY(running.value(QStringLiteral("blocked")).toBool());
        QVERIFY(
            running.value(QStringLiteral("blockers")).toStringList().first().contains(QStringLiteral("Stop it first")));
        f.state = QStringLiteral("exited");
        QVERIFY(!c.preview(containerKey).value(QStringLiteral("blocked")).toBool());

        const QVariantMap vol = c.preview(volumeKey);
        QVERIFY(vol.value(QStringLiteral("danger")).toBool()); // data that lives nowhere else
        QVERIFY(vol.value(QStringLiteral("body")).toString().contains(QStringLiteral("cannot be undone")));
        f.usersOfVolume = {QStringLiteral("db")};
        QVERIFY(c.preview(volumeKey).value(QStringLiteral("blocked")).toBool());
    }

    void aRealRemovalRunsTheEnginesOwnCommandAndReportsItsRefusal()
    {
        Fake f;
        JobQueue queue;
        const ContainerEngine engine = f.engine();
        const QString id(64, QLatin1Char('b'));
        // Succeeds: exactly `podman rmi <id>`.
        Job *job = makeContainerRemovalJob(engine, ContainerObject::Image, {id}, false);
        QSignalSpy done(job, &Job::finished);
        job->start();
        QVERIFY(done.wait(5000));
        QVERIFY(job->success());
        QCOMPARE(f.calls.last(), (QStringList{QStringLiteral("rmi"), id}));
        delete job;

        // Refused by the engine: its own words become the reason, and nothing claims success.
        f.removeError = QStringLiteral("Error: image is in use by a container\nmore text");
        Job *bad = makeContainerRemovalJob(engine, ContainerObject::Image, {id}, false);
        QSignalSpy badDone(bad, &Job::finished);
        bad->start();
        QVERIFY(badDone.wait(5000));
        QVERIFY(!bad->success());
        QCOMPARE(bad->summary(), QStringLiteral("Error: image is in use by a container"));
        delete bad;
    }

    void cleanupOffersOnlyUntaggedImagesNoContainerUses()
    {
        Fake f;
        QTemporaryDir d;
        EmptyBackend empty; // outlives the model that points at it
        ItemListModel inventory;
        JobQueue queue;
        RemovalController removal(&inventory, &queue, Executors(Executors::DryRun), AppImagePaths::sandbox(d.path()));
        removal.setContainerEngine(f.engine());
        // The scan needs the installed list loaded; an empty backend is enough for this section.
        inventory.setBackend(&empty);
        QSignalSpy loaded(&inventory, &ItemListModel::graphChanged);
        inventory.reload();
        QVERIFY(loaded.count() > 0 || loaded.wait(5000));
        QSignalSpy scanned(&removal, &RemovalController::sectionsChanged);
        removal.scan();
        QVERIFY(scanned.wait(15000));

        QVariantMap section;
        for (const QVariant &s : removal.sections()) {
            if (s.toMap().value(QStringLiteral("id")).toString() == QLatin1String("container-images")) {
                section = s.toMap();
            }
        }
        QVERIFY(!section.isEmpty());
        // Of the four images: one is tagged, one untagged is used by a container; only bbbb... is leftover.
        const QVariantList items = section.value(QStringLiteral("items")).toList();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.first().toMap().value(QStringLiteral("key")).toString(),
                 QString(QStringLiteral("image:podman:") +
                         QString(QStringLiteral("bbbbbbbbbbbb2222222222222222222222222222222222222222222222222222"))));
        const QStringList keys{items.first().toMap().value(QStringLiteral("key")).toString()};
        const QVariantMap pv = removal.previewSection(QStringLiteral("container-images"), keys);
        QVERIFY(pv.value(QStringLiteral("ok")).toBool());
        QCOMPARE(pv.value(QStringLiteral("commands")).toStringList(),
                 QStringList{QStringLiteral("podman rmi bbbbbbbbbbbb")});
        QCOMPARE(removal.cleanSection(QStringLiteral("container-images"), keys), 1);
        QTRY_COMPARE(queue.rowCount(), 1);
        QTRY_COMPARE(queue.stateOf(1), JobQueue::Succeeded);
        // Finishing a cleanup makes the controller look again; let that scan end before the fake engine goes away.
        QTest::qWait(100);
        QTRY_VERIFY(!removal.scanning());
    }
};

QTEST_MAIN(ContainersTest)
#include "tst_containers.moc"

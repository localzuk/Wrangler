// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/games/GamesBackend.h"
#include "games/GameScanner.h"
#include "model/GamesController.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

// CurseForge, Prism Launcher, Bottles and the itch.io app, as a made-up home directory with the files they write.
class LaunchersTest : public QObject
{
    Q_OBJECT
    QTemporaryDir home;
    QString p(const QString &rel) const { return home.filePath(rel); }

    static void write(const QString &path, const QByteArray &data)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static const GameEntry *find(const QList<GameEntry> &l, const QString &launcher, const QString &id)
    {
        for (const GameEntry &e : l) {
            if (e.launcher == launcher && e.id == id) {
                return &e;
            }
        }
        return nullptr;
    }
    static QList<GameEntry> of(const QList<GameEntry> &l, const QString &launcher)
    {
        QList<GameEntry> out;
        for (const GameEntry &e : l) {
            if (e.launcher == launcher) {
                out << e;
            }
        }
        return out;
    }
    QList<GameEntry> scan(const QStringList &extra = {}) const
    {
        GamePaths gp{home.path()};
        gp.extraFolders = extra;
        return scanGames(gp);
    }

  private Q_SLOTS:
    void initTestCase()
    {
        // ---- CurseForge, with its root somewhere unusual that only its own settings name.
        const QString root = p(QStringLiteral("Games/mc"));
        const QString settings = QStringLiteral(R"({"minecraftRoot":"%1","maxMemoryAllocation":8192})").arg(root);
        write(p(QStringLiteral(".config/CurseForge/storage.json")),
              QJsonDocument(QJsonObject{{QStringLiteral("minecraft-settings"), settings}}).toJson());
        write(root + QStringLiteral("/Instances/Skies/minecraftinstance.json"),
              R"({"name":"FTB Skies 2 Aero","gameVersion":"1.21.1","baseModLoader":{"name":"neoforge-21.1.248"},
                  "installedModpack":{"name":"FTB Skies 2 Aero"},"manifest":{"name":"FTB Skies 2: Aero"},
                  "installedAddons":[{},{},{}],"isVanilla":false})");
        write(root + QStringLiteral("/Instances/Skies/mods/a.jar"), QByteArray(1000, 'x'));
        write(
            root + QStringLiteral("/Instances/Plain/minecraftinstance.json"),
            R"({"name":"Vanilla","gameVersion":"1.21.11","baseModLoader":null,"isVanilla":true,"installedAddons":[]})");
        write(
            root + QStringLiteral("/Instances/Fab/minecraftinstance.json"),
            R"({"name":"Fabby","gameVersion":"1.21.1","baseModLoader":{"name":"fabric-0.19.5-1.21.1"},"installedAddons":[]})");
        write(root + QStringLiteral("/Instances/Broken/minecraftinstance.json"), "{ not json");
        write(root + QStringLiteral("/Backups/Astro Engineers_1774730802/world/level.dat"), QByteArray(500, 'b'));
        write(root + QStringLiteral("/Install/runtime/x"), QByteArray(300, 'r'));
        write(p(QStringLiteral(".config/CurseForge/Cache/c")), QByteArray(200, 'c'));

        // ---- Prism Launcher: native and Flatpak copies.
        const QString prism = p(QStringLiteral(".local/share/PrismLauncher"));
        write(prism + QStringLiteral("/prismlauncher.cfg"), "[General]\n");
        write(prism + QStringLiteral("/instances/instgroups.json"), "{}");
        write(prism + QStringLiteral("/instances/Cool Pack/instance.cfg"),
              "InstanceType=OneSix\nname=Cool Pack\niconKey=default\n");
        write(
            prism + QStringLiteral("/instances/Cool Pack/mmc-pack.json"),
            R"({"components":[{"uid":"net.minecraft","version":"1.20.1"},{"uid":"net.minecraftforge","version":"47.2.0"}],"formatVersion":1})");
        write(prism + QStringLiteral("/instances/Cool Pack/.minecraft/mods/m.jar"), QByteArray(700, 'm'));
        write(prism + QStringLiteral("/instances/_LAUNCHER_TEMP/x"), "scratch");
        write(prism + QStringLiteral("/libraries/l.jar"), QByteArray(400, 'l'));
        write(prism + QStringLiteral("/java/jdk/bin/java"), QByteArray(900, 'j'));
        write(
            p(QStringLiteral(".var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher/instances/Fly/instance.cfg")),
            "name=Fly\n");

        // ---- Bottles: a normal bottle, one kept elsewhere, and downloaded runners.
        const QString bottles = p(QStringLiteral(".local/share/bottles"));
        write(bottles + QStringLiteral("/bottles/Gaming/bottle.yml"),
              "Name: Gaming\nPath: Gaming\nRunner: soda-9.0-1\nEnvironment: gaming\nExternal_Programs:\n  a: {name: "
              "A}\n  b: {name: B}\n");
        write(bottles + QStringLiteral("/bottles/Gaming/drive_c/f"), QByteArray(2000, 'g'));
        write(bottles + QStringLiteral("/bottles/Moved/bottle.yml"),
              QStringLiteral("Name: Moved\nPath: %1\nCustom_Path: true\nRunner: caffe\nEnvironment: software\n")
                  .arg(p(QStringLiteral("elsewhere/moved")))
                  .toUtf8());
        write(p(QStringLiteral("elsewhere/moved/drive_c/f")), QByteArray(1500, 'm'));
        write(bottles + QStringLiteral("/bottles/NotABottle/readme.txt"), "x");
        write(bottles + QStringLiteral("/runners/soda-9.0-1/bin/wine"), QByteArray(800, 'w'));
        write(bottles + QStringLiteral("/dxvk/dxvk-2.4/x"), QByteArray(100, 'd'));

        // ---- itch: a database with two caves (one in a custom folder), and a folder the database does not know.
        const QString itch = p(QStringLiteral(".config/itch"));
        QVERIFY(QDir().mkpath(itch + QStringLiteral("/db")));
        {
            const QString conn = QStringLiteral("make-itch");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(itch + QStringLiteral("/db/butler.db"));
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE games(id INTEGER PRIMARY KEY, title TEXT)")));
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE install_locations(id TEXT PRIMARY KEY, path TEXT)")));
                QVERIFY(q.exec(
                    QStringLiteral("CREATE TABLE caves(id TEXT PRIMARY KEY, game_id INTEGER, installed_size INTEGER, "
                                   "install_folder_name TEXT, custom_install_folder TEXT, install_location_id TEXT)")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO games VALUES(1,'Celeste'),(2,'Night in the Woods')")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO install_locations VALUES('loc1','%1')")
                                   .arg(itch + QStringLiteral("/apps"))));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO caves VALUES('c1',1,123456,'celeste','','loc1')")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO caves VALUES('c2',2,0,'','%1','loc1')")
                                   .arg(p(QStringLiteral("itchgames/nitw")))));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
        }
        write(itch + QStringLiteral("/apps/celeste/Celeste.bin"), QByteArray(50, 'c'));
        write(p(QStringLiteral("itchgames/nitw/n.bin")), QByteArray(60, 'n'));
        write(itch + QStringLiteral("/apps/orphan/o.bin"), QByteArray(70, 'o'));
        write(itch + QStringLiteral("/apps/.hidden/h"), "h");
    }

    void curseForgeIsFoundThroughItsOwnSettings()
    {
        const auto l = of(scan(), QStringLiteral("curseforge"));
        const GameEntry *skies = find(l, QStringLiteral("curseforge"), QStringLiteral("Skies"));
        QVERIFY(skies);
        QCOMPARE(skies->title, QStringLiteral("FTB Skies 2 Aero"));
        QCOMPARE(
            skies->detail,
            QStringLiteral("Minecraft 1.21.1 · NeoForge 21.1.248 · 3 mod(s)")); // the modpack name equals the title
        QVERIFY(skies->path.endsWith(QStringLiteral("/Instances/Skies")));
        QVERIFY(!skies->runtime);
        QCOMPARE(find(l, QStringLiteral("curseforge"), QStringLiteral("Plain"))->detail,
                 QStringLiteral("Minecraft 1.21.11 · Vanilla"));
        QCOMPARE(find(l, QStringLiteral("curseforge"), QStringLiteral("Fab"))->detail,
                 QStringLiteral("Minecraft 1.21.1 · Fabric 0.19.5"));
        // An instance with unreadable details is still listed, under its folder's name.
        QCOMPARE(find(l, QStringLiteral("curseforge"), QStringLiteral("Broken"))->title, QStringLiteral("Broken"));
    }

    void curseForgeBackupsSharedFilesAndAppDataAreListedAsRuntimes()
    {
        const auto l = of(scan(), QStringLiteral("curseforge"));
        const GameEntry *backup =
            find(l, QStringLiteral("curseforge"), QStringLiteral("backup:Astro Engineers_1774730802"));
        QVERIFY(backup);
        QCOMPARE(backup->title, QStringLiteral("Astro Engineers"));
        QVERIFY(backup->detail.startsWith(QStringLiteral("Backup made 2026-")));
        QVERIFY(backup->runtime);
        QVERIFY(find(l, QStringLiteral("curseforge"), QStringLiteral("install"))->runtime);
        QVERIFY(find(l, QStringLiteral("curseforge"), QStringLiteral("appdata"))->runtime);
    }

    void curseForgeRootCanBeAddedByHandAndIsNotCountedTwice()
    {
        // The same folder, reached by its own settings and added by hand, is one set of instances.
        const int normal = of(scan(), QStringLiteral("curseforge")).size();
        QCOMPARE(of(scan({p(QStringLiteral("Games/mc"))}), QStringLiteral("curseforge")).size(), normal);
        // A folder with no settings pointing at it, only added in Settings.
        const QString other = p(QStringLiteral("Elsewhere/Curse"));
        write(other + QStringLiteral("/minecraft/Instances/Solo/minecraftinstance.json"),
              R"({"name":"Solo","gameVersion":"1.20.1"})");
        QCOMPARE(classifyLauncherFolder(other), QStringLiteral("curseforge"));
        QCOMPARE(classifyLauncherFolder(other + QStringLiteral("/minecraft")), QStringLiteral("curseforge"));
        const auto l = of(scan({other}), QStringLiteral("curseforge"));
        QVERIFY(find(l, QStringLiteral("curseforge"), QStringLiteral("Solo")));
        QCOMPARE(l.size(), normal + 1);
        QDir(other).removeRecursively();
    }

    void prismListsInstancesSharedFilesAndTheFlatpakCopy()
    {
        const auto l = of(scan(), QStringLiteral("prism"));
        const GameEntry *cool = find(l, QStringLiteral("prism"), QStringLiteral("Cool Pack"));
        QVERIFY(cool);
        QCOMPARE(cool->detail, QStringLiteral("Minecraft 1.20.1 · Forge 47.2.0"));
        QVERIFY(!cool->flatpak);
        QVERIFY(!find(l, QStringLiteral("prism"), QStringLiteral("_LAUNCHER_TEMP"))); // the launcher's scratch folder
        QVERIFY(find(l, QStringLiteral("prism"), QStringLiteral("shared:libraries"))->runtime);
        QCOMPARE(find(l, QStringLiteral("prism"), QStringLiteral("shared:java"))->title,
                 QStringLiteral("Java runtimes"));
        const GameEntry *fly = find(l, QStringLiteral("prism"), QStringLiteral("Fly"));
        QVERIFY(fly);
        QVERIFY(fly->flatpak);
        QCOMPARE(classifyLauncherFolder(p(QStringLiteral(".local/share/PrismLauncher"))), QStringLiteral("prism"));
    }

    void bottlesListsBottlesWhereTheyReallyAre()
    {
        const auto l = of(scan(), QStringLiteral("bottles"));
        const GameEntry *g = find(l, QStringLiteral("bottles"), QStringLiteral("Gaming"));
        QVERIFY(g);
        QCOMPARE(g->detail, QStringLiteral("Wine prefix · gaming · soda-9.0-1 · 2 program(s)"));
        QVERIFY(g->path.endsWith(QStringLiteral("/bottles/Gaming")));
        const GameEntry *m = find(l, QStringLiteral("bottles"), QStringLiteral("Moved"));
        QVERIFY(m);
        QVERIFY(m->path.endsWith(QStringLiteral("elsewhere/moved"))); // a bottle kept elsewhere is measured there
        QVERIFY(!find(l, QStringLiteral("bottles"), QStringLiteral("NotABottle"))); // no bottle.yml: not a bottle
        QVERIFY(find(l, QStringLiteral("bottles"), QStringLiteral("tool:runners/soda-9.0-1"))->runtime);
        QCOMPARE(find(l, QStringLiteral("bottles"), QStringLiteral("tool:dxvk/dxvk-2.4"))->detail,
                 QStringLiteral("dxvk build"));
        QCOMPARE(classifyLauncherFolder(p(QStringLiteral(".local/share/bottles"))), QStringLiteral("bottles"));
        QCOMPARE(classifyLauncherFolder(p(QStringLiteral(".local/share/bottles/bottles"))), QStringLiteral("bottles"));
    }

    void itchReadsItsDatabaseAndKeepsTheFoldersItDoesNotKnow()
    {
        auto l = of(scan(), QStringLiteral("itch"));
        const GameEntry *celeste = find(l, QStringLiteral("itch"), QStringLiteral("c1"));
        QVERIFY(celeste);
        QCOMPARE(celeste->title, QStringLiteral("Celeste"));
        QCOMPARE(celeste->size, qint64(123456)); // itch's own count
        QVERIFY(celeste->path.endsWith(QStringLiteral("/apps/celeste")));
        const GameEntry *nitw = find(l, QStringLiteral("itch"), QStringLiteral("c2"));
        QVERIFY(nitw);
        QVERIFY(nitw->path.endsWith(QStringLiteral("itchgames/nitw"))); // a custom install folder wins
        QCOMPARE(nitw->size, qint64(-1));                               // 0 recorded: measured from the disk instead
        const GameEntry *orphan = find(l, QStringLiteral("itch"), QStringLiteral("folder:orphan"));
        QVERIFY(orphan); // in itch's apps folder, unknown to the database
        QVERIFY(!find(l, QStringLiteral("itch"), QStringLiteral("folder:celeste"))); // already described
        QVERIFY(!find(l, QStringLiteral("itch"), QStringLiteral("folder:.hidden")));
        QCOMPARE(classifyLauncherFolder(p(QStringLiteral(".config/itch"))), QStringLiteral("itch"));
    }

    void anItchDatabaseWithOtherColumnsStillGivesItsFolders()
    {
        QTemporaryDir h;
        const QString itch = h.filePath(QStringLiteral(".config/itch"));
        QVERIFY(QDir().mkpath(itch + QStringLiteral("/db")));
        {
            const QString conn = QStringLiteral("odd-itch");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(itch + QStringLiteral("/db/butler.db"));
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE caves(id TEXT, whatever TEXT)")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO caves VALUES('c1','x')")));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
        }
        QVERIFY(QDir().mkpath(itch + QStringLiteral("/apps/Some Game")));
        QFile f(itch + QStringLiteral("/apps/Some Game/g"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        const auto l = of(scanGames(GamePaths{h.path()}), QStringLiteral("itch"));
        QVERIFY(find(l, QStringLiteral("itch"), QStringLiteral("folder:Some Game"))); // the folder is still listed
    }

    void sizesAreMeasuredAndTheBackendNamesTheLaunchers()
    {
        GamesBackend backend(GamePaths{home.path()});
        const Inventory inv = backend.readInventory();
        QHash<QString, Item> byId;
        for (const Item &it : inv.items) {
            byId.insert(it.ref.id, it);
        }
        const Item skies = byId.value(QStringLiteral("curseforge:Skies"));
        QCOMPARE(skies.origin, QStringLiteral("CurseForge"));
        QVERIFY(skies.installedSize >= 1000);
        QCOMPARE(byId.value(QStringLiteral("prism:Cool Pack")).origin, QStringLiteral("Prism Launcher"));
        QCOMPARE(byId.value(QStringLiteral("bottles:Gaming")).origin, QStringLiteral("Bottles"));
        QCOMPARE(byId.value(QStringLiteral("itch:c1")).origin, QStringLiteral("itch.io"));
        QVERIFY(byId.value(QStringLiteral("bottles:Moved")).installedSize >= 1500);
        QCOMPARE(byId.value(QStringLiteral("curseforge:backup:Astro Engineers_1774730802")).kind, Kind::Runtime);
        QVERIFY(byId.value(QStringLiteral("curseforge:Skies")).explicitlyInstalled);
    }

    void theControllerKnowsTheNewLaunchersAndStartsTheCurseForgeAppImage()
    {
        write(p(QStringLiteral("Applications/curseforge-latest-linux.AppImage")), "#!/bin/sh\n");
        QVERIFY(QFile::setPermissions(p(QStringLiteral("Applications/curseforge-latest-linux.AppImage")),
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        GamesController c(GamePaths{home.path()});
        c.setSystemFlatpakDir(p(QStringLiteral("no-system-flatpaks"))); // not this machine's real ones
        QStringList started;
        c.setLauncherCheck([](const QString &prog) { return prog == QLatin1String("prismlauncher"); });
        c.setStarter([&](const QString &prog, const QStringList &args) {
            started << prog + QLatin1Char(' ') + args.join(QLatin1Char(' '));
            return true;
        });
        QVariantMap byId;
        for (const QVariant &v : c.launchers()) {
            byId.insert(v.toMap().value(QStringLiteral("id")).toString(), v);
        }
        QCOMPARE(byId.size(), 7);
        QVERIFY(byId.value(QStringLiteral("curseforge"))
                    .toMap()
                    .value(QStringLiteral("installed"))
                    .toBool()); // the AppImage
        QVERIFY(byId.value(QStringLiteral("prism")).toMap().value(QStringLiteral("installed")).toBool());
        QVERIFY(!byId.value(QStringLiteral("bottles")).toMap().value(QStringLiteral("installed")).toBool());
        QVERIFY(c.modify(QStringLiteral("curseforge"), QStringLiteral("Skies")));
        QVERIFY(started.last().endsWith(QStringLiteral("/Applications/curseforge-latest-linux.AppImage ")));
        QVERIFY(c.modify(QStringLiteral("prism"), QStringLiteral("Cool Pack")));
        QCOMPARE(started.last(), QStringLiteral("prismlauncher "));
        QCOMPARE(c.describeFolder(p(QStringLiteral(".local/share/bottles"))), QStringLiteral("Bottles"));
        QCOMPARE(c.describeFolder(p(QStringLiteral(".config/itch"))), QStringLiteral("itch.io app"));
    }
};

QTEST_MAIN(LaunchersTest)
#include "tst_launchers.moc"

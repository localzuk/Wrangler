// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/games/GamesBackend.h"
#include "games/GameScanner.h"
#include "graph/SystemGraph.h"
#include "model/GamesController.h"
#include "model/Preferences.h"

#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

// A made-up home directory with the files the launchers really write.
class GamesTest : public QObject
{
    Q_OBJECT
    QTemporaryDir home;

    static void write(const QString &path, const QByteArray &data)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QByteArray manifest(const QString &id, const QString &name, int flags, qint64 size, const QString &dir)
    {
        return QStringLiteral(
                   "\"AppState\"\n{\n\t\"appid\"\t\t\"%1\"\n\t\"name\"\t\t\"%2\"\n\t\"StateFlags\"\t\t\"%3\"\n"
                   "\t\"installdir\"\t\t\"%5\"\n\t\"SizeOnDisk\"\t\t\"%4\"\n\t\"InstalledDepots\"\n\t{\n"
                   "\t\t\"228981\"\n\t\t{\n\t\t\t\"manifest\"\t\t\"1\"\n\t\t}\n\t}\n}\n")
            .arg(id, name)
            .arg(flags)
            .arg(size)
            .arg(dir)
            .toUtf8();
    }
    QString p(const QString &rel) const { return home.filePath(rel); }

    static const GameEntry *find(const QList<GameEntry> &l, const QString &launcher, const QString &title)
    {
        for (const GameEntry &e : l) {
            if (e.launcher == launcher && e.title == title) {
                return &e;
            }
        }
        return nullptr;
    }

  private Q_SLOTS:
    void initTestCase()
    {
        // ---- Steam: two libraries, a game, a runtime, a half-installed game, and a hand-added Proton.
        const QString steam = p(QStringLiteral(".local/share/Steam"));
        const QString second = p(QStringLiteral("SteamLibrary"));
        write(steam + QStringLiteral("/steamapps/libraryfolders.vdf"),
              QStringLiteral("\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"%1\"\n\t\t\"apps\"\n\t\t{\n"
                             "\t\t\t\"1\"\t\t\"2\"\n\t\t}\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"%2\"\n\t}\n}\n")
                  .arg(steam, second)
                  .toUtf8());
        write(steam + QStringLiteral("/steamapps/appmanifest_100.acf"),
              manifest(QStringLiteral("100"), QStringLiteral("Factorio"), 4, 1000, QStringLiteral("Factorio")));
        write(steam + QStringLiteral("/steamapps/appmanifest_228980.acf"),
              manifest(QStringLiteral("228980"), QStringLiteral("Steamworks Common Redistributables"), 4, 500,
                       QStringLiteral("Steamworks Shared")));
        write(steam + QStringLiteral("/steamapps/appmanifest_1493710.acf"),
              manifest(QStringLiteral("1493710"), QStringLiteral("Proton Experimental"), 4, 800,
                       QStringLiteral("Proton - Experimental")));
        write(steam + QStringLiteral("/steamapps/appmanifest_300.acf"),
              manifest(QStringLiteral("300"), QStringLiteral("Downloading Game"), 1026, 5, QStringLiteral("DG")));
        // An update Steam has recorded as waiting (StateFlags 6 = installed + update required).
        write(steam + QStringLiteral("/steamapps/appmanifest_400.acf"),
              manifest(QStringLiteral("400"), QStringLiteral("Needs Update"), 6, 10, QStringLiteral("NU")));
        write(second + QStringLiteral("/steamapps/appmanifest_200.acf"),
              manifest(QStringLiteral("200"), QStringLiteral("Baldur's Gate 3"), 4, 3000, QStringLiteral("BG3")));
        write(steam + QStringLiteral("/compatibilitytools.d/GE-Proton10-27/compatibilitytool.vdf"), "x");
        // Library art: a small hashed icon for Factorio, only the big cover for Baldur's Gate 3.
        write(steam + QStringLiteral("/appcache/librarycache/100/d866cae7ea1e471fdbc206287111f1b642373bd9.jpg"), "i");
        write(steam + QStringLiteral("/appcache/librarycache/100/library_600x900.jpg"), "c");
        write(steam + QStringLiteral("/appcache/librarycache/200/library_600x900.jpg"), "c");

        // ---- Lutris: a Wine game, a game it runs through Steam (listed under Steam only), a runner.
        const QString lutris = p(QStringLiteral(".local/share/lutris"));
        const QString lutrisFlatpak = p(QStringLiteral(".var/app/net.lutris.Lutris/data/lutris"));
        auto makeDb = [](const QString &dir, const QList<QVariantList> &rows) {
            QVERIFY(QDir().mkpath(dir));
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("fixture"));
                db.setDatabaseName(dir + QStringLiteral("/pga.db"));
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE games (id INTEGER PRIMARY KEY, name TEXT, runner TEXT, "
                                              "directory TEXT, installed INTEGER, service TEXT, slug TEXT)")));
                q.prepare(QStringLiteral("INSERT INTO games VALUES (?,?,?,?,?,?,?)"));
                for (const QVariantList &r : rows) {
                    for (const QVariant &v : r) {
                        q.addBindValue(v);
                    }
                    QVERIFY(q.exec());
                }
            }
            QSqlDatabase::removeDatabase(QStringLiteral("fixture"));
        };
        const QVariantList ubisoft{
            4,         QStringLiteral("Ubisoft Connect"), QStringLiteral("wine"), p(QStringLiteral("Games/ubisoft")), 1,
            QString(), QStringLiteral("ubisoft-connect")};
        makeDb(lutris,
               {ubisoft,
                {1, QStringLiteral("Cyberpunk 2077"), QStringLiteral("steam"), QString(), 1, QStringLiteral("steam"),
                 QStringLiteral("cyberpunk-2077")},
                // Lutris's own shortcut for a game the Ubisoft store installed; it never recorded a folder.
                {5, QStringLiteral("Assassin's Creed: Shadows"), QStringLiteral("wine"), QString(), 1, QString(),
                 QStringLiteral("assassins-creed-shadows")},
                {9, QStringLiteral("Not Installed"), QStringLiteral("linux"), QString(), 0, QString(), QString()}});
        // The Flatpak Lutris registers the very same Ubisoft Connect install.
        makeDb(lutrisFlatpak, {ubisoft});
        const QString inner =
            p(QStringLiteral("Games/ubisoft/drive_c/Program Files (x86)/Ubisoft/Ubisoft Game Launcher/games/"));
        write(inner + QStringLiteral("Anno 117/data.bin"), QByteArray(5000, 'a'));
        write(inner + QStringLiteral("Assassin's Creed Shadows/data.bin"), QByteArray(3000, 'b'));
        write(p(QStringLiteral("Games/ubisoft/game.bin")), QByteArray(2048, 'x'));
        write(p(QStringLiteral(".local/share/icons/hicolor/128x128/apps/lutris_ubisoft-connect.png")), "png");
        write(lutris + QStringLiteral("/runners/wine/lutris-7.2-2-x86_64/bin/wine"), "w");

        // ---- Heroic: GOG (size as text, title from the library cache), Epic, a sideloaded app, a tool.
        const QString heroic = p(QStringLiteral(".config/heroic"));
        write(
            heroic + QStringLiteral("/gog_store/installed.json"),
            R"({"installed":[{"appName":"1998527297","install_path":"/g/Fallout 4 GOTY","install_size":"2 KiB","is_dlc":false},
                  {"appName":"555","install_path":"/g/dlc","install_size":"1 KiB","is_dlc":true}]})");
        write(heroic + QStringLiteral("/store_cache/gog_library.json"),
              R"({"games":[{"app_name":"1998527297","title":"Fallout 4"}]})");
        write(heroic + QStringLiteral("/legendaryConfig/legendary/installed.json"),
              R"({"Fortnite":{"title":"Fortnite","install_path":"/e/Fortnite","install_size":4096}})");
        write(heroic + QStringLiteral("/nile_config/nile/installed.json"), "[]");
        write(
            heroic + QStringLiteral("/sideload_apps/library.json"),
            R"({"games":[{"app_name":"abc","title":"Vortex Mod Manager","folder_name":"/s/Vortex","is_installed":true},
                  {"app_name":"def","title":"Gone","folder_name":"/s/Gone","is_installed":false}]})");
        write(heroic + QStringLiteral("/tools/proton/GE-Proton9-1/proton"), "p");
        write(heroic + QStringLiteral("/tools/winetricks"), "a file, not a build");
        write(heroic + QStringLiteral("/icons/abc.png"), "png");
    }

    void parsesKeyValues()
    {
        const VdfNode n = parseVdf("\"A\"\n{\n  // comment\n  \"k\" \"v w\"\n  \"B\" { \"x\" \"1\" }\n}\n");
        const VdfNode *a = n.child(QStringLiteral("A"));
        QVERIFY(a);
        QCOMPARE(a->text(QStringLiteral("k")), QStringLiteral("v w"));
        QCOMPARE(a->child(QStringLiteral("B"))->text(QStringLiteral("x")), QStringLiteral("1"));
        QVERIFY(parseVdf("\"unterminated").kids.size() <= 1); // junk does not crash
    }

    void humanSizes()
    {
        QCOMPARE(parseHumanSize(QStringLiteral("2 KiB")), qint64(2048));
        QCOMPARE(parseHumanSize(QStringLiteral("34.85 GiB")), qint64(34.85 * 1024 * 1024 * 1024));
        QCOMPARE(parseHumanSize(QStringLiteral("nonsense")), qint64(-1));
    }

    void steamGamesAndRuntimesAreSeparated()
    {
        const QList<GameEntry> all = scanGames({home.path()});
        const GameEntry *f = find(all, QStringLiteral("steam"), QStringLiteral("Factorio"));
        QVERIFY(f);
        QVERIFY(!f->runtime);
        QCOMPARE(f->size, qint64(1000));
        QVERIFY(find(all, QStringLiteral("steam"), QStringLiteral("Baldur's Gate 3")));   // the second library
        QVERIFY(!find(all, QStringLiteral("steam"), QStringLiteral("Downloading Game"))); // not fully installed
        for (const QString &rt :
             {QStringLiteral("Proton Experimental"), QStringLiteral("Steamworks Common Redistributables"),
              QStringLiteral("GE-Proton10-27")}) {
            const GameEntry *e = find(all, QStringLiteral("steam"), rt);
            QVERIFY2(e, qPrintable(rt));
            QVERIFY(e->runtime);
        }
    }

    void steamRecordsWhichGamesAreWaitingForAnUpdate()
    {
        const QList<GameEntry> all = scanSteamGames({home.path()});
        QVERIFY(!all.isEmpty());
        for (const GameEntry &e : all) {
            QCOMPARE(e.launcher, QStringLiteral("steam")); // this scan is Steam only
            QCOMPARE(e.updateBytes >= 0, e.title == QLatin1String("Needs Update"));
        }
    }

    void iconsComeFromWhatTheLaunchersAlreadyKeep()
    {
        const QList<GameEntry> all = scanGames({home.path()});
        // Steam: the small hashed icon wins over the big cover; with only the cover, the cover is used.
        QVERIFY(find(all, QStringLiteral("steam"), QStringLiteral("Factorio"))
                    ->icon.endsWith(QStringLiteral("d866cae7ea1e471fdbc206287111f1b642373bd9.jpg")));
        QVERIFY(find(all, QStringLiteral("steam"), QStringLiteral("Baldur's Gate 3"))
                    ->icon.endsWith(QStringLiteral("library_600x900.jpg")));
        QVERIFY(
            find(all, QStringLiteral("steam"), QStringLiteral("Proton Experimental"))->icon.isEmpty()); // none cached
        QVERIFY(find(all, QStringLiteral("lutris"), QStringLiteral("Ubisoft Connect"))
                    ->icon.endsWith(QStringLiteral("lutris_ubisoft-connect.png")));
        QVERIFY(find(all, QStringLiteral("heroic"), QStringLiteral("Vortex Mod Manager"))
                    ->icon.endsWith(QStringLiteral("/icons/abc.png")));
        QVERIFY(find(all, QStringLiteral("heroic"), QStringLiteral("Fortnite"))->icon.isEmpty());
        for (const GameEntry &e : all) {
            QVERIFY(e.icon.isEmpty() || QFileInfo(e.icon).isFile());
        }
    }

    void aStoreInsideAWinePrefixIsNotChargedForTheGamesItInstalled()
    {
        QList<GameEntry> all = scanGames({home.path()});
        measureSizes(all);
        int stores = 0;
        for (const GameEntry &e : all) {
            stores += e.launcher == QLatin1String("lutris") && e.title == QLatin1String("Ubisoft Connect");
        }
        QCOMPARE(stores, 1); // the native and the Flatpak Lutris register one install, not two
        const GameEntry *store = find(all, QStringLiteral("lutris"), QStringLiteral("Ubisoft Connect"));
        QVERIFY(store->detail.contains(QStringLiteral("both Lutris")));
        QCOMPARE(store->inside, 2);
        QCOMPARE(store->size, qint64(2048)); // the launcher's own files: the games are counted in their own entries

        const GameEntry *anno = find(all, QStringLiteral("lutris"), QStringLiteral("Anno 117"));
        QVERIFY(anno); // found in the store's own games folder, though Lutris never listed it
        QVERIFY(anno->detail.contains(QStringLiteral("Installed by Ubisoft Connect")));
        QCOMPARE(anno->size, qint64(5000));

        // Lutris's shortcut for the other game takes that folder instead of a second entry appearing for it.
        const GameEntry *ac = find(all, QStringLiteral("lutris"), QStringLiteral("Assassin's Creed: Shadows"));
        QVERIFY(ac);
        QCOMPARE(ac->size, qint64(3000));
        QVERIFY(!find(all, QStringLiteral("lutris"), QStringLiteral("Assassin's Creed Shadows")));
    }

    void lutrisReadsItsDatabaseAndSkipsSteamGames()
    {
        const QList<GameEntry> all = scanGames({home.path()});
        QVERIFY(find(all, QStringLiteral("lutris"), QStringLiteral("Ubisoft Connect")));
        QVERIFY(find(all, QStringLiteral("lutris"), QStringLiteral("Ubisoft Connect"))
                    ->detail.startsWith(QStringLiteral("wine")));
        QVERIFY(!find(all, QStringLiteral("lutris"), QStringLiteral("Cyberpunk 2077")));
        QVERIFY(!find(all, QStringLiteral("lutris"), QStringLiteral("Not Installed")));
        const GameEntry *runner = find(all, QStringLiteral("lutris"), QStringLiteral("lutris-7.2-2-x86_64"));
        QVERIFY(runner);
        QVERIFY(runner->runtime);
    }

    void heroicReadsEveryStore()
    {
        const QList<GameEntry> all = scanGames({home.path()});
        const GameEntry *gog = find(all, QStringLiteral("heroic"), QStringLiteral("Fallout 4")); // title from the cache
        QVERIFY(gog);
        QCOMPARE(gog->detail, QStringLiteral("GOG"));
        QCOMPARE(gog->size, qint64(2048));
        QVERIFY(!find(all, QStringLiteral("heroic"), QStringLiteral("dlc")));
        QCOMPARE(find(all, QStringLiteral("heroic"), QStringLiteral("Fortnite"))->size, qint64(4096));
        QVERIFY(find(all, QStringLiteral("heroic"), QStringLiteral("Vortex Mod Manager")));
        QVERIFY(!find(all, QStringLiteral("heroic"), QStringLiteral("Gone")));
        const GameEntry *tool = find(all, QStringLiteral("heroic"), QStringLiteral("GE-Proton9-1"));
        QVERIFY(tool && tool->runtime);
        QVERIFY(!find(all, QStringLiteral("heroic"), QStringLiteral("winetricks")));
    }

    void sizesAreMeasuredForWhatTheLauncherDoesNotRecord()
    {
        QList<GameEntry> all = scanGames({home.path()});
        measureSizes(all);
        QCOMPARE(find(all, QStringLiteral("lutris"), QStringLiteral("Ubisoft Connect"))->size, qint64(2048));
        QVERIFY(find(all, QStringLiteral("steam"), QStringLiteral("GE-Proton10-27"))->size > 0);
        QCOMPARE(find(all, QStringLiteral("steam"), QStringLiteral("Factorio"))->size,
                 qint64(1000)); // kept as recorded
    }

    void theInventoryHoldsGamesAsApplicationsAndRuntimesAsRuntimes()
    {
        GamesBackend backend({home.path()});
        const Inventory inv = backend.readInventory();
        QVERIFY(!inv.items.isEmpty());
        auto find = [&](const QString &name) -> const Item * {
            for (const Item &i : inv.items) {
                if (i.name == name) {
                    return &i;
                }
            }
            return nullptr;
        };
        const Item *factorio = find(QStringLiteral("Factorio"));
        QVERIFY(factorio);
        QCOMPARE(factorio->ref.source, Source::Game);
        QCOMPARE(factorio->kind, Kind::Application);
        QVERIFY(factorio->explicitlyInstalled);
        QCOMPARE(factorio->origin, QStringLiteral("Steam"));
        QCOMPARE(factorio->installedSize, qint64(1000));
        QVERIFY(factorio->icon.startsWith(QStringLiteral("file://")));
        const GamesBackend::Parsed id = GamesBackend::parseItemId(factorio->ref.id);
        QCOMPARE(id.launcher, QStringLiteral("steam"));
        QCOMPARE(id.id, QStringLiteral("100"));
        QVERIFY(!id.flatpak);

        const Item *proton = find(QStringLiteral("Proton Experimental"));
        QVERIFY(proton);
        QCOMPARE(proton->kind, Kind::Runtime);
        QVERIFY(!proton->explicitlyInstalled);

        // The ids round-trip, including the Flatpak launcher's.
        GameEntry fp;
        fp.launcher = QStringLiteral("lutris");
        fp.id = QStringLiteral("runner:wine/x");
        fp.flatpak = true;
        const GamesBackend::Parsed back = GamesBackend::parseItemId(GamesBackend::itemId(fp));
        QCOMPARE(back.launcher, QStringLiteral("lutris"));
        QCOMPARE(back.id, QStringLiteral("runner:wine/x"));
        QVERIFY(back.flatpak);
    }

    void gamesAndRuntimesAreNeverOrphansAndNeverRemovable()
    {
        GamesBackend backend({home.path()});
        const Inventory inv = backend.readInventory();
        const SystemGraph graph = SystemGraph::build(inv);
        for (int i = 0; i < graph.nodeCount(); ++i) {
            QVERIFY2(!graph.isOrphan(i), qPrintable(graph.item(i).name)); // a runtime is not "needed by nothing"
        }
        QVERIFY(graph.orphans().isEmpty());
    }

    void launchersKeptInUnusualPlacesAreStillFound()
    {
        QTemporaryDir h;
        const QString base = h.path();
        auto put = [](const QString &path, const QByteArray &data) {
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        };
        // XDG_DATA_HOME moved: Steam lives under it, not under ~/.local/share.
        put(base + QStringLiteral("/xdgdata/Steam/steamapps/appmanifest_11.acf"),
            manifest(QStringLiteral("11"), QStringLiteral("In Moved Data Dir"), 4, 111, QStringLiteral("a")));
        // Steam installed as a Snap.
        put(base + QStringLiteral("/snap/steam/common/.local/share/Steam/steamapps/appmanifest_12.acf"),
            manifest(QStringLiteral("12"), QStringLiteral("Snap Steam Game"), 4, 222, QStringLiteral("b")));
        // XDG_CONFIG_HOME moved: Heroic's config is under it.
        put(base + QStringLiteral("/xdgconfig/heroic/gog_store/installed.json"),
            R"({"installed":[{"appName":"9","title":"In Moved Config Dir","install_path":"/g/x","install_size":"1 KiB"}]})");
        // A library on another drive, and a Heroic config folder somewhere odd, both added by the user.
        put(base + QStringLiteral("/Elsewhere/SteamLib/steamapps/appmanifest_13.acf"),
            manifest(QStringLiteral("13"), QStringLiteral("On Another Drive"), 4, 333, QStringLiteral("c")));
        put(base + QStringLiteral("/Odd/HeroicConfig/sideload_apps/library.json"),
            R"({"games":[{"app_name":"z","title":"In Odd Heroic Folder","folder_name":"/s/z","is_installed":true}]})");

        GamePaths paths;
        paths.home = base;
        paths.dataHome = base + QStringLiteral("/xdgdata");
        paths.configHome = base + QStringLiteral("/xdgconfig");
        QList<GameEntry> without = scanGames(paths);
        QVERIFY(find(without, QStringLiteral("steam"), QStringLiteral("In Moved Data Dir")));
        const GameEntry *snap = find(without, QStringLiteral("steam"), QStringLiteral("Snap Steam Game"));
        QVERIFY(snap);
        QVERIFY(snap->snap);
        QVERIFY(find(without, QStringLiteral("heroic"), QStringLiteral("In Moved Config Dir")));
        QVERIFY(!find(without, QStringLiteral("steam"), QStringLiteral("On Another Drive"))); // nobody told it
        QVERIFY(!find(without, QStringLiteral("heroic"), QStringLiteral("In Odd Heroic Folder")));

        paths.extraFolders = {base + QStringLiteral("/Elsewhere/SteamLib"), base + QStringLiteral("/Odd/HeroicConfig"),
                              base + QStringLiteral("/Nothing/Here")};
        const QList<GameEntry> withExtra = scanGames(paths);
        QVERIFY(find(withExtra, QStringLiteral("steam"), QStringLiteral("On Another Drive")));
        QVERIFY(find(withExtra, QStringLiteral("heroic"), QStringLiteral("In Odd Heroic Folder")));

        // A steamapps folder picked directly counts as its library, and a folder is not counted twice.
        paths.extraFolders = {base + QStringLiteral("/Elsewhere/SteamLib/steamapps"),
                              base + QStringLiteral("/Elsewhere/SteamLib")};
        int n = 0;
        for (const GameEntry &e : scanGames(paths)) {
            n += e.title == QLatin1String("On Another Drive");
        }
        QCOMPARE(n, 1);
    }

    void foldersAreRecognisedByWhatIsInThem()
    {
        QTemporaryDir h;
        auto touch = [&](const QString &rel) {
            QVERIFY(QDir().mkpath(QFileInfo(h.filePath(rel)).absolutePath()));
            QFile f(h.filePath(rel));
            QVERIFY(f.open(QIODevice::WriteOnly));
        };
        touch(QStringLiteral("a/steamapps/x"));
        touch(QStringLiteral("b/pga.db"));
        touch(QStringLiteral("c/legendaryConfig/x"));
        touch(QStringLiteral("d/random.txt"));
        QCOMPARE(classifyLauncherFolder(h.filePath(QStringLiteral("a"))), QStringLiteral("steam"));
        QCOMPARE(classifyLauncherFolder(h.filePath(QStringLiteral("b"))), QStringLiteral("lutris"));
        QCOMPARE(classifyLauncherFolder(h.filePath(QStringLiteral("c"))), QStringLiteral("heroic"));
        QCOMPARE(classifyLauncherFolder(h.filePath(QStringLiteral("d"))), QString());
        QCOMPARE(classifyLauncherFolder(h.filePath(QStringLiteral("missing"))), QString());
        GamesController c({h.path()});
        QCOMPARE(c.describeFolder(h.filePath(QStringLiteral("b"))), QStringLiteral("Lutris"));
        QCOMPARE(c.describeFolder(h.filePath(QStringLiteral("d"))), QString());
    }

    void theFolderListIsKeptTidyAndRemembered()
    {
        QTemporaryDir h;
        const QString file = h.filePath(QStringLiteral("rc"));
        {
            Preferences prefs(file);
            QVERIFY(prefs.gameFolders().isEmpty());
            prefs.setGameFolders({QStringLiteral("/one/"), QStringLiteral("/one"), QStringLiteral("relative/dir"),
                                  QStringLiteral("/two")});
            QCOMPARE(prefs.gameFolders(), (QStringList{QStringLiteral("/one"), QStringLiteral("/two")}));
        }
        Preferences again(file);
        QCOMPARE(again.gameFolders(), (QStringList{QStringLiteral("/one"), QStringLiteral("/two")}));
    }

    void theSnapCopyOfSteamIsOpenedThroughSnap()
    {
        QTemporaryDir h;
        QVERIFY(QDir().mkpath(h.filePath(QStringLiteral("snap/steam"))));
        GamesController c({h.path()});
        QStringList started;
        c.setLauncherCheck([](const QString &prog) { return prog == QLatin1String("snap"); }); // no native Steam
        c.setStarter([&](const QString &prog, const QStringList &args) {
            started << prog + QLatin1Char(' ') + args.join(QLatin1Char(' '));
            return true;
        });
        QVERIFY(c.modify(QStringLiteral("steam"), QStringLiteral("100"), QStringLiteral("snap")));
        QCOMPARE(started.last(), QStringLiteral("snap run steam steam://nav/games/details/100"));
        GameEntry e;
        e.launcher = QStringLiteral("steam");
        e.id = QStringLiteral("100");
        e.snap = true;
        const GamesBackend::Parsed p = GamesBackend::parseItemId(GamesBackend::itemId(e));
        QVERIFY(p.snap);
        QVERIFY(!p.flatpak);
        QCOMPARE(p.launcher, QStringLiteral("steam"));
    }

    void theControllerOpensTheLauncher()
    {
        GamesController c({home.path()});
        QStringList started;
        c.setLauncherCheck(
            [](const QString &prog) { return prog == QLatin1String("steam") || prog == QLatin1String("lutris"); });
        c.setStarter([&](const QString &prog, const QStringList &args) {
            started << prog + QLatin1Char(' ') + args.join(QLatin1Char(' '));
            return true;
        });
        QVERIFY(c.modify(QStringLiteral("steam"), QStringLiteral("100")));
        QCOMPARE(started.last(), QStringLiteral("steam steam://nav/games/details/100"));
        QVERIFY(c.modify(QStringLiteral("steam"), QStringLiteral("tool:GE-Proton10-27")));
        QCOMPARE(started.last(), QStringLiteral("steam steam://open/main")); // a tool has no page of its own
        QVERIFY(c.modify(QStringLiteral("lutris"), QStringLiteral("4")));
        QCOMPARE(started.last(), QStringLiteral("lutris "));

        QSignalSpy notices(&c, &GamesController::notice);
        QVERIFY(!c.modify(QStringLiteral("heroic"), QStringLiteral("abc"))); // not installed
        QCOMPARE(notices.count(), 1);

        const QVariantList launchers = c.launchers();
        QCOMPARE(launchers.size(), 3);
        QVERIFY(launchers.at(0).toMap().value(QStringLiteral("installed")).toBool());
        QVERIFY(!launchers.at(2).toMap().value(QStringLiteral("installed")).toBool());
    }
};

QTEST_MAIN(GamesTest)
#include "tst_games.moc"

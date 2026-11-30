// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FakeServers.h"

#include "backends/fake/FakeBackend.h"
#include "backends/games/GamesBackend.h"
#include "games/GameScanner.h"
#include "games/ProtonDb.h"
#include "model/Preferences.h"

#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

using namespace Wrangler;

namespace
{
QByteArray le32(quint32 v)
{
    QByteArray b(4, 0);
    qToLittleEndian(v, b.data());
    return b;
}
QByteArray le64(qint64 v)
{
    QByteArray b(8, 0);
    qToLittleEndian(v, b.data());
    return b;
}
struct App {
    quint32 id;
    QByteArray name, type, oslist;
};
// appinfo.vdf, format 29 (keys in a table at the end), as tst_steamlibrary builds it.
QByteArray appInfo(const QList<App> &apps)
{
    const QList<QByteArray> keys{"appinfo", "common", "name", "type", "icon", "oslist", "appid"};
    auto key = [&](const char *k) { return le32(quint32(keys.indexOf(k))); };
    auto text = [&](const char *k, const QByteArray &v) { return '\x01' + key(k) + v + '\0'; };
    QByteArray body;
    for (const App &a : apps) {
        const QByteArray kv = '\0' + key("appinfo") + '\x02' + key("appid") + le32(a.id) + '\0' + key("common") +
                              text("name", a.name) + text("type", a.type) + text("icon", QByteArray(40, 'a')) +
                              text("oslist", a.oslist) + "\x08\x08\x08";
        const QByteArray data = QByteArray(60, 0) + kv;
        body += le32(a.id) + le32(quint32(data.size())) + data;
    }
    body += le32(0);
    QByteArray strings = le32(quint32(keys.size()));
    for (const QByteArray &k : keys) {
        strings += k + '\0';
    }
    return le32(0x07564429) + le32(1) + le64(16 + body.size()) + body + strings;
}
QByteArray manifest(const QString &id, const char *name)
{
    return QStringLiteral("\"AppState\"\n{\n\t\"appid\"\t\t\"%1\"\n\t\"name\"\t\t\"%2\"\n\t\"StateFlags\"\t\t\"4\"\n"
                          "\t\"installdir\"\t\t\"%2\"\n\t\"SizeOnDisk\"\t\t\"10\"\n}\n")
        .arg(id, QString::fromUtf8(name))
        .toUtf8();
}
} // namespace

class ProtonDbTest : public QObject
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
    static const GameEntry *find(const QList<GameEntry> &l, const QString &title)
    {
        for (const GameEntry &e : l) {
            if (e.title == title) {
                return &e;
            }
        }
        return nullptr;
    }
    GamePaths paths() const
    {
        GamePaths g;
        g.home = home.path();
        return g;
    }

  private Q_SLOTS:
    void initTestCase()
    {
        // Steam: a native game, a Windows one, one forced onto Proton, one Steam knows nothing about; and in the
        // library (not installed) a game other launchers have too, and two games sharing a name.
        const QString steam = p(QStringLiteral(".local/share/Steam"));
        write(steam + QStringLiteral("/steamapps/appmanifest_100.acf"), manifest(QStringLiteral("100"), "Native One"));
        write(steam + QStringLiteral("/steamapps/appmanifest_200.acf"), manifest(QStringLiteral("200"), "Windows One"));
        write(steam + QStringLiteral("/steamapps/appmanifest_250.acf"), manifest(QStringLiteral("250"), "Forced"));
        write(steam + QStringLiteral("/steamapps/appmanifest_260.acf"), manifest(QStringLiteral("260"), "Unknown"));
        write(steam + QStringLiteral("/appcache/appinfo.vdf"),
              appInfo({{100, "Native One", "Game", "windows,linux"},
                       {200, "Windows One", "Game", "windows"},
                       {250, "Forced", "Game", "windows,macos,linux"},
                       {500, "Assassin's Creed\xc2\xae Shadows", "Game", "windows"},
                       {600, "Twin", "Game", "windows"},
                       {601, "Twin", "Game", "windows"}}));
        for (const char *id : {"500", "600", "601"}) {
            write(steam + QStringLiteral("/appcache/librarycache/%1/library_600x900.jpg").arg(QLatin1String(id)), "c");
        }
        write(steam + QStringLiteral("/config/config.vdf"),
              "\"InstallConfigStore\"\n{\n\t\"Software\"\n\t{\n\t\t\"Valve\"\n\t\t{\n\t\t\t\"Steam\"\n\t\t\t{\n"
              "\t\t\t\t\"CompatToolMapping\"\n\t\t\t\t{\n"
              "\t\t\t\t\t\"250\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"name\"\t\t\"proton_experimental\"\n\t\t\t\t\t}\n"
              "\t\t\t\t\t\"0\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"name\"\t\t\"proton_9\"\n\t\t\t\t\t}\n"
              "\t\t\t\t\t\"260\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"name\"\t\t\"\"\n\t\t\t\t\t}\n"
              "\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n}\n");

        // Heroic: a GOG game the umu database knows, and a Linux build from GOG.
        const QString heroic = p(QStringLiteral(".config/heroic"));
        write(heroic + QStringLiteral("/gog_store/installed.json"),
              R"({"installed":[{"appName":"1998527297","platform":"windows","install_path":"/g/F4","is_dlc":false},
                               {"appName":"42","platform":"linux","install_path":"/g/Tux","is_dlc":false}]})");
        write(heroic + QStringLiteral("/store_cache/gog_library.json"),
              R"({"games":[{"app_name":"1998527297","title":"Fallout 4 GOTY"},{"app_name":"42","title":"Twin"}]})");
        write(heroic + QStringLiteral("/store_cache/umu.json"),
              R"({"gog_1998527297":"umu-377160","gog_42":"umu-notsteam","__timestamp":{}})");

        // Lutris: a Wine game also in the Steam library, a native one, and one sharing a name with two Steam games.
        const QString lutris = p(QStringLiteral(".local/share/lutris"));
        QVERIFY(QDir().mkpath(lutris));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("fixture"));
            db.setDatabaseName(lutris + QStringLiteral("/pga.db"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(
                q.exec(QStringLiteral("CREATE TABLE games (id INTEGER PRIMARY KEY, name TEXT, runner TEXT, "
                                      "directory TEXT, installed INTEGER, service TEXT, slug TEXT, platform TEXT)")));
            QVERIFY(q.exec(QStringLiteral(
                "INSERT INTO games VALUES (1, 'Assassin''s Creed: Shadows', 'wine', '', 1, '', 'acs', 'Windows'), "
                "(2, 'Tux Racer', 'linux', '', 1, '', 'tux', 'Linux'), (3, 'Twin', 'wine', '', 1, '', 'twin', '')")));
        }
        QSqlDatabase::removeDatabase(QStringLiteral("fixture"));
    }

    void steamSaysWhatRunsNatively()
    {
        const QList<GameEntry> all = scanGames(paths());
        QCOMPARE(find(all, QStringLiteral("Native One"))->platform, QStringLiteral("linux"));
        QCOMPARE(find(all, QStringLiteral("Windows One"))->platform, QStringLiteral("windows"));
        // A Linux build the user told Steam to run through Proton anyway: Proton is what matters for it.
        QCOMPARE(find(all, QStringLiteral("Forced"))->platform, QStringLiteral("windows"));
        QVERIFY(find(all, QStringLiteral("Unknown"))->platform.isEmpty()); // an empty tool name is Steam's default
        QCOMPARE(find(all, QStringLiteral("Windows One"))->steamAppId, QStringLiteral("200"));
        QCOMPARE(find(all, QStringLiteral("Windows One"))->steamAppIdFrom, QStringLiteral("steam"));
    }

    void heroicUsesTheUmuDatabaseAndItsPlatform()
    {
        const QList<GameEntry> all = scanGames(paths());
        const GameEntry *f4 = find(all, QStringLiteral("Fallout 4 GOTY"));
        QVERIFY(f4);
        QCOMPARE(f4->platform, QStringLiteral("windows"));
        QCOMPARE(f4->steamAppId, QStringLiteral("377160"));
        QCOMPARE(f4->steamAppIdFrom, QStringLiteral("umu"));
        // A Linux build needs no rating, and a umu id that is not a Steam app id is no Steam app id.
        for (const GameEntry &e : all) {
            if (e.launcher == QLatin1String("heroic") && e.title == QLatin1String("Twin")) {
                QCOMPARE(e.platform, QStringLiteral("linux"));
                QVERIFY(e.steamAppId.isEmpty());
            }
        }
    }

    void otherLaunchersMatchSteamByNameOnlyWhenCertain()
    {
        const QList<GameEntry> all = scanGames(paths());
        const GameEntry *acs = nullptr;
        const GameEntry *twin = nullptr;
        for (const GameEntry &e : all) {
            if (e.launcher == QLatin1String("lutris") && e.title.startsWith(QLatin1String("Assassin"))) {
                acs = &e;
            }
            if (e.launcher == QLatin1String("lutris") && e.title == QLatin1String("Twin")) {
                twin = &e;
            }
        }
        QVERIFY(acs && twin);
        // Punctuation and ® aside, one Steam game has this name.
        QCOMPARE(acs->platform, QStringLiteral("windows"));
        QCOMPARE(acs->steamAppId, QStringLiteral("500"));
        QCOMPARE(acs->steamAppIdFrom, QStringLiteral("name"));
        // Two Steam games are called Twin: which one is a guess, so no rating.
        QVERIFY(twin->steamAppId.isEmpty());
        // Native Lutris games are left alone.
        QCOMPARE(find(all, QStringLiteral("Tux Racer"))->platform, QStringLiteral("linux"));
        QVERIFY(find(all, QStringLiteral("Tux Racer"))->steamAppId.isEmpty());
    }

    void theInventoryCarriesIt()
    {
        GamesBackend backend;
        backend.setPaths(paths());
        const Inventory inv = backend.readInventory();
        bool seen = false;
        for (const Item &i : inv.items) {
            if (i.name == QLatin1String("Windows One")) {
                QCOMPARE(i.steamAppId, QStringLiteral("200"));
                QCOMPARE(i.platform, QStringLiteral("windows"));
                seen = true;
            }
        }
        QVERIFY(seen);
    }

    void helpers()
    {
        QCOMPARE(steamAppIdFromUmu(QStringLiteral("umu-1091500")), QStringLiteral("1091500"));
        QVERIFY(steamAppIdFromUmu(QStringLiteral("umu-starcitizen")).isEmpty());
        QVERIFY(steamAppIdFromUmu(QStringLiteral("umu-0")).isEmpty());
        QVERIFY(steamAppIdFromUmu(QStringLiteral("1091500")).isEmpty());
        QCOMPARE(steamPlatform(QStringLiteral("windows,linux"), false), QStringLiteral("linux"));
        QCOMPARE(steamPlatform(QStringLiteral("windows,macos"), false), QStringLiteral("windows"));
        QCOMPARE(steamPlatform(QStringLiteral("linux"), true), QStringLiteral("windows"));
        QVERIFY(steamPlatform(QString(), false).isEmpty());
        QVERIFY(steamCompatToolMapping("garbage").isEmpty());
    }

    void parsesTheSummary()
    {
        const auto r = parseProtonDbSummary(R"({"bestReportedTier":"platinum","confidence":"strong","score":0.77,
            "tier":"gold","total":2813,"trendingTier":"platinum"})");
        QVERIFY(r);
        QVERIFY(r->reported);
        QCOMPARE(r->tier, QStringLiteral("gold"));
        QCOMPARE(r->trendingTier, QStringLiteral("platinum"));
        QCOMPARE(r->total, 2813);
        QCOMPARE(r->confidence, QStringLiteral("strong"));
        QVERIFY(!parseProtonDbSummary("<html>rate limited</html>"));
        QVERIFY(!parseProtonDbSummary(R"({"tier":"<b>evil</b>"})")); // only the tiers ProtonDB has
        QCOMPARE(protonDbPage(QStringLiteral("1091500")), QStringLiteral("https://www.protondb.com/app/1091500"));
        QVERIFY(protonDbPage(QStringLiteral("1/../x")).isEmpty());
        QCOMPARE(protonTierLabel(QStringLiteral("borked")), QStringLiteral("Borked"));
    }

    // One request per game on screen, newest first; a 404 means no reports; answers are kept for a week, in a file.
    void fetchesAsksOnceAndRemembers()
    {
        fakes::FakeServer server;
        server.routes.insert(QStringLiteral("/api/v1/reports/summaries/200.json"),
                             {200, "application/json", R"({"tier":"platinum","trendingTier":"gold","total":12})"});
        QTemporaryDir state;
        Preferences prefs(state.filePath(QStringLiteral("rc")));
        const QString cache = state.filePath(QStringLiteral("protondb.json"));
        {
            ProtonDb db(cache, &prefs);
            db.setBase(server.base());
            db.setTiming(0, 0);
            QSignalSpy ready(&db, &ProtonDb::ratingReady);
            QVERIFY(!db.rating(QStringLiteral("200")).value(QStringLiteral("known")).toBool());
            db.want(QStringLiteral("not a number"));
            db.want(QStringLiteral("999"));
            db.want(QStringLiteral("200"));
            QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 2, 10000);
            QCOMPARE(ready.first().at(0).toString(), QStringLiteral("200")); // the newest wish first
            const QVariantMap r = db.rating(QStringLiteral("200"));
            QVERIFY(r.value(QStringLiteral("reported")).toBool());
            QCOMPARE(r.value(QStringLiteral("label")).toString(), QStringLiteral("Platinum"));
            QCOMPARE(r.value(QStringLiteral("trendingLabel")).toString(), QStringLiteral("Gold"));
            QCOMPARE(r.value(QStringLiteral("url")).toString(), QStringLiteral("https://www.protondb.com/app/200"));
            const QVariantMap none = db.rating(QStringLiteral("999"));
            QVERIFY(none.value(QStringLiteral("known")).toBool());
            QVERIFY(!none.value(QStringLiteral("reported")).toBool());
            QCOMPARE(server.requested.size(), 2);
            QVERIFY(server.requested.contains(QStringLiteral("GET /api/v1/reports/summaries/200.json")));
            db.want(QStringLiteral("200")); // fresh: not asked again
            QTest::qWait(100);
            QCOMPARE(server.requested.size(), 2);
        }
        // A new start reads the file instead of asking.
        ProtonDb again(cache, &prefs);
        again.setBase(server.base());
        QCOMPARE(again.rating(QStringLiteral("200")).value(QStringLiteral("tier")).toString(),
                 QStringLiteral("platinum"));
        again.want(QStringLiteral("200"));
        QTest::qWait(100);
        QCOMPARE(server.requested.size(), 2);
        // A week later it is asked again.
        again.setMaxAge(-1);
        again.setTiming(0, 0);
        QSignalSpy ready(&again, &ProtonDb::ratingReady);
        again.want(QStringLiteral("200"));
        QVERIFY(ready.wait(10000));
        QCOMPARE(server.requested.size(), 3);
    }

    void switchedOffItAsksNothing()
    {
        fakes::FakeServer server;
        QTemporaryDir state;
        Preferences prefs(state.filePath(QStringLiteral("rc")));
        prefs.setProtonDb(false);
        ProtonDb db(state.filePath(QStringLiteral("protondb.json")), &prefs);
        db.setBase(server.base());
        db.setTiming(0, 0);
        QVERIFY(!db.enabled());
        db.want(QStringLiteral("200"));
        QTest::qWait(200);
        QVERIFY(server.requested.isEmpty());
        QSignalSpy changed(&db, &ProtonDb::enabledChanged);
        prefs.setProtonDb(true);
        QCOMPARE(changed.count(), 1);
        QVERIFY(Preferences(state.filePath(QStringLiteral("rc"))).protonDb()); // kept
    }

    void theFakeBackendAnswersWithoutTheNetwork()
    {
        ProtonDb db(QString(), nullptr);
        db.setBase(QStringLiteral("http://127.0.0.1:1")); // would fail if it were asked
        db.setResponder(&FakeBackend::protonDbAnswer);
        QSignalSpy ready(&db, &ProtonDb::ratingReady);
        db.want(QStringLiteral("1086940"));
        QCOMPARE(ready.count(), 1);
        QCOMPARE(db.rating(QStringLiteral("1086940")).value(QStringLiteral("tier")).toString(),
                 QStringLiteral("platinum"));
        int games = 0;
        for (const Item &i : FakeBackend::fixture().items) {
            games += i.ref.source == Source::Game && !i.steamAppId.isEmpty();
        }
        QVERIFY(games >= 4);
    }
};

QTEST_GUILESS_MAIN(ProtonDbTest)
#include "tst_protondb.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/Matcher.h"
#include "catalog/SteamDescriptions.h"
#include "games/SteamLibrary.h"
#include "model/GamesController.h"
#include "model/Preferences.h"

#include <QDir>
#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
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
    QByteArray name, type, icon, oslist;
};

// An appinfo.vdf the way Steam writes it: format 29 (keys in a table at the end) or 28 (keys in place).
QByteArray appInfo(const QList<App> &apps, bool table)
{
    const QList<QByteArray> keys{"appinfo", "common", "name", "type", "icon", "oslist", "appid"};
    auto key = [&](const char *k) { return table ? le32(quint32(keys.indexOf(k))) : QByteArray(k) + '\0'; };
    auto text = [&](const char *k, const QByteArray &v) { return '\x01' + key(k) + v + '\0'; };
    QByteArray body;
    for (const App &a : apps) {
        QByteArray kv = '\0' + key("appinfo") + '\x02' + key("appid") + le32(a.id) + '\0' + key("common") +
                        text("name", a.name) + text("type", a.type) + text("icon", a.icon) + text("oslist", a.oslist) +
                        "\x08\x08\x08";
        const QByteArray data = QByteArray(60, 0) + kv;
        body += le32(a.id) + le32(quint32(data.size())) + data;
    }
    body += le32(0);
    if (!table) {
        return le32(0x07564428) + le32(1) + body;
    }
    QByteArray strings = le32(quint32(keys.size()));
    for (const QByteArray &k : keys) {
        strings += k + '\0';
    }
    return le32(0x07564429) + le32(1) + le64(16 + body.size()) + body + strings;
}

void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

const QByteArray Hash(40, 'a');
} // namespace

class SteamLibraryTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void readsBothFormats_data()
    {
        QTest::addColumn<bool>("table");
        QTest::newRow("format 29") << true;
        QTest::newRow("format 28") << false;
    }
    void readsBothFormats()
    {
        QFETCH(bool, table);
        const QByteArray data =
            appInfo({{400, "Portal", "Game", Hash, "windows,linux"}, {500, "Other", "Game", "", ""}}, table);
        const auto apps = parseSteamAppInfo(data, {QStringLiteral("400")});
        QCOMPARE(apps.size(), 1); // only what was asked for
        const SteamAppInfo a = apps.value(QStringLiteral("400"));
        QCOMPARE(a.name, QStringLiteral("Portal"));
        QCOMPARE(a.type, QStringLiteral("game"));
        QCOMPARE(a.icon, QString::fromLatin1(Hash));
        QCOMPARE(a.oslist, QStringLiteral("windows,linux"));
    }

    void damagedFilesDoNotCrash()
    {
        const QByteArray good = appInfo({{400, "Portal", "Game", Hash, "linux"}}, true);
        const QSet<QString> want{QStringLiteral("400")};
        for (qsizetype n = 0; n < good.size(); ++n) {
            parseSteamAppInfo(good.left(n), want); // truncated anywhere
        }
        for (qsizetype i = 0; i < good.size(); ++i) {
            QByteArray bad = good;
            bad[i] = '\xff';
            parseSteamAppInfo(bad, want);
        }
        QVERIFY(parseSteamAppInfo("nonsense", want).isEmpty());
    }

    void listsOnlyGamesSteamHasArtFor()
    {
        QTemporaryDir dir;
        GamePaths paths;
        paths.home = dir.path();
        paths.dataHome = dir.filePath(QStringLiteral("data"));
        paths.configHome = dir.filePath(QStringLiteral("config"));
        const QString root = dir.filePath(QStringLiteral("data/Steam"));
        write(root + QStringLiteral("/appcache/appinfo.vdf"), appInfo({{400, "Portal", "Game", Hash, "windows"},
                                                                       {401, "Portal Soundtrack", "Music", "", ""},
                                                                       {402, "Never fetched", "game", "", ""}},
                                                                      true));
        const QString icon =
            root + QStringLiteral("/appcache/librarycache/400/") + QString::fromLatin1(Hash) + QStringLiteral(".jpg");
        write(icon, "x");
        write(root + QStringLiteral("/appcache/librarycache/401/header.jpg"), "x");
        const QList<SteamGame> games = steamLibrary(paths);
        QCOMPARE(games.size(), 1);
        QCOMPARE(games.first().appid, QStringLiteral("400"));
        QCOMPARE(games.first().icon, QFileInfo(icon).canonicalFilePath());
        QVERIFY(!games.first().flatpak && !games.first().snap);
        QVERIFY(games.first().description.isEmpty());
        // What Steam saved when the game's library page was opened.
        write(root + QStringLiteral("/userdata/123/config/librarycache/400.json"),
              R"([["badge",{}],["descriptions",{"version":4,"data":{"strSnippet":"Think with portals."}}]])");
        QCOMPARE(steamLibrary(paths).first().description, QStringLiteral("Think with portals."));
    }

    void aGameIsNotMergedWithAPackageOfTheSameName()
    {
        CatalogEntry game;
        game.ref = {Source::Game, QStringLiteral("400")};
        game.name = QStringLiteral("Portal");
        CatalogEntry package;
        package.ref = {Source::Native, QStringLiteral("portal")};
        package.name = QStringLiteral("portal");
        CatalogEntry flatpak;
        flatpak.ref = {Source::Flatpak, QStringLiteral("app/org.example.Portal/x86_64/stable")};
        flatpak.name = QStringLiteral("Portal");
        const auto apps = Matcher({}, {}).group({game, package, flatpak});
        QCOMPARE(apps.size(), 2); // the packages still match each other
    }

    void storeTextIsMadePlain()
    {
        QCOMPARE(steamPlainText(QStringLiteral("The &quot;Cake&quot; &amp;<br>more&#33; &#x41; &bogus; <b>x</b>")),
                 QStringLiteral("The \"Cake\" & more! A &bogus; x"));
        bool answered = false;
        QCOMPARE(parseSteamAppDetails(R"({"400":{"success":true,"data":{"short_description":"Hi"}}})",
                                      QStringLiteral("400"), &answered),
                 QStringLiteral("Hi"));
        QVERIFY(answered);
        QVERIFY(parseSteamAppDetails(R"({"400":{"success":false}})", QStringLiteral("400"), &answered).isEmpty());
        QVERIFY(answered);
        parseSteamAppDetails("null", QStringLiteral("400"), &answered);
        QVERIFY(!answered);
    }

    void theStoreIsAskedOnceAndRefusalsAreRetried()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QStringList asked;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&asked, s] {
                asked << QString::fromLatin1(s->readLine()).trimmed();
                const bool refuse = asked.size() == 1;
                const QByteArray body =
                    refuse ? QByteArray() : R"({"400":{"success":true,"data":{"short_description":"Portals."}}})";
                s->write(QByteArray(refuse ? "HTTP/1.1 429 Too Many" : "HTTP/1.1 200 OK") +
                         "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" +
                         body);
                s->disconnectFromHost();
            });
        });
        QTemporaryDir dir;
        const QString cache = dir.filePath(QStringLiteral("d.json"));
        SteamDescriptions d(cache);
        d.setBase(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
        d.setTiming(10, 50);
        QSignalSpy ready(&d, &SteamDescriptions::ready);
        d.want(QStringLiteral("400&x=1")); // not an app number: ignored
        d.want(QStringLiteral("400"));
        QVERIFY(ready.wait(5000));
        QCOMPARE(asked.size(), 2);
        QVERIFY(asked.last().contains(QStringLiteral("appids=400&")));
        QCOMPARE(d.text(QStringLiteral("400")), QStringLiteral("Portals."));
        d.want(QStringLiteral("400"));
        QTest::qWait(100);
        QCOMPARE(asked.size(), 2);                                                                  // remembered
        QCOMPARE(SteamDescriptions(cache).text(QStringLiteral("400")), QStringLiteral("Portals.")); // across runs
    }

    void theLibraryCanBeSwitchedOff()
    {
        QTemporaryDir dir;
        const quint32 bit = 1u << int(Source::Game);
        {
            Preferences p(dir.filePath(QStringLiteral("rc")));
            QVERIFY(p.sourceMask() & bit); // on by default, though it is not one of the package sources
            p.setSteamLibrary(false);
            QVERIFY(!(p.sourceMask() & bit));
        }
        QVERIFY(!Preferences(dir.filePath(QStringLiteral("rc"))).steamLibrary()); // remembered
    }

    void installingAsksSteam()
    {
        GamesController c;
        c.setLauncherCheck([](const QString &p) { return p == QLatin1String("steam"); });
        QStringList ran;
        c.setStarter([&](const QString &prog, const QStringList &args) {
            ran << prog + QLatin1Char(' ') + args.join(QLatin1Char(' '));
            return true;
        });
        QVERIFY(c.installSteam(QStringLiteral("400")));
        QCOMPARE(ran, QStringList{QStringLiteral("steam steam://install/400")});
        QVERIFY(!c.installSteam(QStringLiteral("400/../x"))); // only an app number
        QCOMPARE(ran.size(), 1);
    }
};

QTEST_MAIN(SteamLibraryTest)
#include "tst_steamlibrary.moc"

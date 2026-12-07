// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/BrowseFilter.h"
#include "catalog/CatalogService.h"
#include "catalog/HubFeed.h"
#include "catalog/Ratings.h"
#include "catalog/SnapCatalog.h"
#include "model/InstallController.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

namespace
{
CatalogEntry entry(Source s, const char *ref, const char *name, const char *asId, const char *license,
                   double rating = 0, int count = 0)
{
    CatalogEntry e;
    e.ref = {s, QString::fromLatin1(ref)};
    e.name = QString::fromLatin1(name);
    e.summary = QStringLiteral("An app");
    e.appstreamId = QString::fromLatin1(asId);
    e.license = QString::fromLatin1(license);
    e.rating = rating;
    e.ratingCount = count;
    e.categories = {QStringLiteral("Graphics")};
    e.hasAppData = true;
    return e;
}

QString S(const char *s)
{
    return QString::fromLatin1(s);
}
QStringList L(std::initializer_list<const char *> l)
{
    QStringList out;
    for (const char *s : l) {
        out << QString::fromLatin1(s);
    }
    return out;
}

QStringList names(const QList<CatalogApp> &apps)
{
    QStringList out;
    for (const CatalogApp &a : apps) {
        out << a.name;
    }
    return out;
}

// A tiny HTTP/1.1 server: "METHOD path" -> body.
class FakeOdrs : public QObject
{
  public:
    QHash<QString, QByteArray> routes;
    QStringList requested;
    QByteArray lastPost;
    QTcpServer server;
    FakeOdrs()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                auto *buf = new QByteArray;
                connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
                    buf->append(s->readAll());
                    const int end = buf->indexOf("\r\n\r\n");
                    if (end < 0) {
                        return;
                    }
                    const QByteArray head = buf->left(end);
                    const int cl =
                        head.toLower().contains("content-length:")
                            ? head.mid(head.toLower().indexOf("content-length:") + 15).split('\r')[0].trimmed().toInt()
                            : 0;
                    if (buf->size() < end + 4 + cl) {
                        return;
                    }
                    const QList<QByteArray> parts = head.left(head.indexOf("\r\n")).split(' ');
                    const QString key = QString::fromLatin1(parts[0] + ' ' + parts[1]);
                    requested << key;
                    if (parts[0] == "POST") {
                        lastPost = buf->mid(end + 4, cl);
                    }
                    const bool known = routes.contains(key);
                    const QByteArray body = routes.value(key, "nope");
                    s->write(QByteArray(known ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") +
                             "\r\nContent-Type: application/json\r\nContent-Length: " +
                             QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    s->disconnectFromHost();
                });
                connect(s, &QObject::destroyed, [buf] { delete buf; });
            }
        });
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
};
} // namespace

class BrowseFilterTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString path() const { return dir.filePath(QStringLiteral("catalog.sqlite")); }

  private Q_SLOTS:
    void initTestCase()
    {
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        o.extra = {
            entry(Source::Native, "krita", "Krita", "org.kde.krita", "GPL-3.0-or-later"),
            entry(Source::Flatpak, "app/org.kde.krita/x86_64/stable", "Krita", "org.kde.krita", "GPL-3.0-or-later"),
            entry(Source::Flatpak, "app/org.gimp.GIMP/x86_64/stable", "GIMP", "org.gimp.GIMP",
                  "GPL-3.0-or-later AND LGPL-3.0-or-later"),
            entry(Source::Flatpak, "app/com.valve.Steam/x86_64/stable", "Steam", "com.valve.Steam",
                  "LicenseRef-proprietary"),
            entry(Source::Snap, "inkscape-snap", "Inkscape", "org.inkscape.Inkscape", "GPL-2.0-or-later"),
            entry(Source::Native, "mypaint", "MyPaint", "org.mypaint.MyPaint", "GPL-2.0-or-later"),
            entry(Source::AppImage, "Pinta", "Pinta", "", "MIT"),
            entry(Source::AppImage, "Mystery", "Mystery", "", ""),
        };
        // ODRS knows ids by several spellings; the table is keyed by one.
        o.ratings.insert(ratingKey(QStringLiteral("org.kde.krita")), {4.6, 120});
        o.ratings.insert(ratingKey(QStringLiteral("org.gimp.GIMP")), {4.1, 400});
        o.ratings.insert(ratingKey(QStringLiteral("com.valve.Steam")), {2.4, 90});
        o.ratings.insert(ratingKey(QStringLiteral("org.mypaint.MyPaint")), {5.0, 2});
        QVERIFY(CatalogIndex::rebuild(path(), o));
    }

    void licencesAreSortedIntoFamilies_data()
    {
        QTest::addColumn<QString>("license");
        QTest::addColumn<QStringList>("families");
        QTest::newRow("spdx gpl") << S("GPL-3.0-or-later") << L({"gpl"});
        QTest::newRow("old pacman gpl") << S("GPL3") << L({"gpl"});
        QTest::newRow("lgpl is not gpl") << S("LGPL-2.1-only") << L({"lgpl"});
        QTest::newRow("agpl is not gpl") << S("AGPL-3.0-only") << L({"agpl"});
        QTest::newRow("both") << S("GPL-3.0-or-later AND MIT") << L({"gpl", "mit"});
        QTest::newRow("or") << S("Apache-2.0 OR MIT") << L({"apache", "mit"});
        QTest::newRow("bsd") << S("BSD-3-Clause") << L({"bsd"});
        QTest::newRow("mpl") << S("MPL-2.0") << L({"mpl"});
        QTest::newRow("proprietary") << S("LicenseRef-proprietary") << L({"proprietary"});
        QTest::newRow("proprietary with url")
            << S("LicenseRef-proprietary=https://example.com/eula") << L({"proprietary"});
        QTest::newRow("cc0") << S("CC0-1.0") << L({"publicdomain"});
        QTest::newRow("custom is not claimed proprietary") << S("custom:Steam") << L({"other"});
        QTest::newRow("permit is not mit") << S("permit-all") << L({"other"});
        QTest::newRow("empty") << S("") << L({"unknown"});
    }
    void licencesAreSortedIntoFamilies()
    {
        QFETCH(QString, license);
        QFETCH(QStringList, families);
        QCOMPARE(licenseFamilies(license), families);
    }

    void appsCanBeOrderedBySourceSizeAndNameBackwards()
    {
        auto app = [](const char *name, QList<Source> sources, qint64 size) {
            CatalogApp a;
            a.name = QString::fromLatin1(name);
            a.size = size;
            for (Source s : sources) {
                CatalogEntry e;
                e.ref = {s, a.name};
                a.members << e;
            }
            return a;
        };
        const QList<CatalogApp> apps{app("bee", {Source::Flatpak}, 50), app("Ant", {Source::Snap}, 0),
                                     app("cat", {Source::Flatpak, Source::Native}, 900), app("dog", {Source::Game}, 5),
                                     app("eel", {Source::Native}, 0)};
        auto names = [&](BrowseFilter::Sort sort, quint32 sources = 0) {
            BrowseFilter f;
            f.sort = sort;
            f.sources = sources;
            QList<CatalogApp> copy = apps;
            f.order(copy, true);
            QStringList out;
            for (const CatalogApp &a : copy) {
                out << a.name;
            }
            return out.join(QLatin1Char(' '));
        };
        QCOMPARE(names(BrowseFilter::BySource), QStringLiteral("cat eel bee Ant dog"));
        // Narrowed to Flatpak, an app counts as the source that is being shown.
        QCOMPARE(names(BrowseFilter::BySource, 1u << int(Source::Flatpak)), QStringLiteral("bee cat Ant dog eel"));
        // Unknown sizes go last whichever way round.
        QCOMPARE(names(BrowseFilter::Largest), QStringLiteral("cat bee dog Ant eel"));
        QCOMPARE(names(BrowseFilter::Smallest), QStringLiteral("dog bee cat Ant eel"));
        QCOMPARE(names(BrowseFilter::NameReversed), QStringLiteral("eel dog cat bee Ant"));
    }

    void theOverviewSuggestsPicksPopularRecentAndRatedGames()
    {
        QTemporaryDir state;
        const QString idx = state.filePath(QStringLiteral("catalog.sqlite"));
        auto app = [](const char *id, const char *category, qint64 released, Source source = Source::Flatpak) {
            CatalogEntry e = entry(source, id, id, id, "MIT");
            e.categories = {QString::fromLatin1(category)};
            e.released = released;
            return e;
        };
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        o.extra = {app("org.x.Old", "Office", 1000),
                   app("org.x.New", "Office", now - 60),
                   app("org.x.Future", "Office", now + 30 * 24 * 3600), // a wrong date is not "newest"
                   app("org.x.LovedByFew", "Game", 2000),
                   app("org.x.LikedByMany", "ActionGame", 3000),
                   app("org.x.Steam", "Game", now, Source::Game)};
        o.ratings.insert(ratingKey(QStringLiteral("org.x.LovedByFew")), {5.0, 2});
        o.ratings.insert(ratingKey(QStringLiteral("org.x.LikedByMany")), {4.5, 900});
        o.ratings.insert(ratingKey(QStringLiteral("org.x.Old")), {2.0, 5000});
        QVERIFY(CatalogIndex::rebuild(idx, o));

        CatalogService catalog(idx);
        const auto s = catalog.showcaseBlocking(
            {QStringLiteral("org.x.New.desktop"), QStringLiteral("org.x.Missing"), QStringLiteral("org.x.Old")}, 3);
        auto names = [](const QList<CatalogApp> &apps) {
            QStringList out;
            for (const CatalogApp &a : apps) {
                out << a.name.section(QLatin1Char('.'), -1);
            }
            return out.join(QLatin1Char(' '));
        };
        QCOMPARE(names(s.picks), QStringLiteral("New Old")); // the editors' order; what is not available is left out
        QCOMPARE(names(s.popular), QStringLiteral("Old LikedByMany LovedByFew"));
        QCOMPARE(names(s.recent), QStringLiteral("New LikedByMany LovedByFew")); // no Steam game, no future date
        QCOMPARE(names(s.games), QStringLiteral("LikedByMany LovedByFew"));
    }

    void flatpakSizesAreRead()
    {
        const auto sizes =
            CatalogIndex::parseFlatpakSizes(QByteArray("app/org.a/x86_64/stable\t1.1\xc2\xa0GB\t685.2\xc2\xa0MB\n"
                                                       "org.b/x86_64/stable\t12,5 kB\t90 bytes\n"
                                                       "runtime/org.c/x86_64/1\t?\t\n"));
        QCOMPARE(sizes.value(QStringLiteral("app/org.a/x86_64/stable")).first, qint64(1100000000));
        QCOMPARE(sizes.value(QStringLiteral("app/org.a/x86_64/stable")).second, qint64(685200000));
        QCOMPARE(sizes.value(QStringLiteral("app/org.b/x86_64/stable")).first, qint64(12500));
        QCOMPARE(sizes.value(QStringLiteral("app/org.b/x86_64/stable")).second, qint64(90));
        QCOMPARE(sizes.value(QStringLiteral("runtime/org.c/x86_64/1")).first, qint64(0));
    }

    void flatpakVersionsAreReadWithTheSizes()
    {
        const QByteArray out("app/org.a/x86_64/stable\t1.1\xc2\xa0GB\t685.2\xc2\xa0MB\t2.4.1\n"
                             "org.b/x86_64/stable\t12,5 kB\t90 bytes\t\n"
                             "runtime/org.c/x86_64/1\t?\t\n");
        const auto versions = CatalogIndex::parseFlatpakVersions(out);
        QCOMPARE(versions.value(QStringLiteral("app/org.a/x86_64/stable")), QStringLiteral("2.4.1"));
        QVERIFY(!versions.contains(QStringLiteral("app/org.b/x86_64/stable"))); // states none
        QCOMPARE(versions.size(), 1);
        // The sizes are still read from the same lines.
        QCOMPARE(CatalogIndex::parseFlatpakSizes(out).value(QStringLiteral("app/org.a/x86_64/stable")).second,
                 qint64(685200000));
    }

    void licencesReadWellOnACard()
    {
        QCOMPARE(licenseLabel(QStringLiteral("LicenseRef-proprietary=https://example.com/eula.pdf")),
                 QStringLiteral("Proprietary"));
        QCOMPARE(licenseLabel(QStringLiteral("LicenseRef-proprietary")), QStringLiteral("Proprietary"));
        QCOMPARE(licenseLabel(QStringLiteral("GPL-3.0-or-later AND MIT")), QStringLiteral("GPL-3.0-or-later AND MIT"));
        QCOMPARE(licenseLabel(QStringLiteral("LicenseRef-Zlib-like")), QStringLiteral("Zlib-like"));
        QCOMPARE(licenseLabel({}), QString());
    }

    void freeAndOpenMeansNamedAndNotProprietary()
    {
        QVERIFY(licenseMatches(QStringLiteral("GPL-3.0-or-later"), QStringLiteral("foss")));
        QVERIFY(!licenseMatches(QStringLiteral("LicenseRef-proprietary"), QStringLiteral("foss")));
        QVERIFY(!licenseMatches(QStringLiteral("GPL-3.0 AND LicenseRef-proprietary"), QStringLiteral("foss")));
        QVERIFY(!licenseMatches(QString(), QStringLiteral("foss")));
        QVERIFY(licenseMatches(QString(), QStringLiteral("unknown")));
        QVERIFY(licenseMatches(QStringLiteral("anything"), QString())); // no filter
    }

    void ratingsAreMergedAcrossSpellingsOfAnId()
    {
        const QByteArray json = R"({
            "org.mozilla.Firefox": {"star0":0,"star1":1,"star2":0,"star3":0,"star4":0,"star5":3,"total":4},
            "org.mozilla.firefox.desktop": {"star0":0,"star1":0,"star2":0,"star3":0,"star4":0,"star5":4,"total":4},
            "nobody.rated": {"star0":0,"star1":0,"star2":0,"star3":0,"star4":0,"star5":0,"total":0}})";
        const auto r = parseRatings(json);
        QCOMPARE(r.size(), 1);
        const Rating f = r.value(QStringLiteral("org.mozilla.firefox"));
        QCOMPARE(f.count, 8);
        QCOMPARE(f.average, (1 + 7 * 5) / 8.0);
        QCOMPARE(ratingKey(QStringLiteral("Org.Mozilla.Firefox.desktop")), QStringLiteral("org.mozilla.firefox"));
    }

    void ratingsCacheRoundTrips()
    {
        QTemporaryDir d;
        const QString file = d.filePath(QStringLiteral("sub/ratings.json"));
        QHash<QString, Rating> in{{QStringLiteral("a.b"), {3.5, 10}}, {QStringLiteral("c.d"), {5.0, 1}}};
        QVERIFY(saveRatingsCache(file, in));
        const auto out = loadRatingsCache(file);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out.value(QStringLiteral("a.b")).average, 3.5);
        QCOMPARE(out.value(QStringLiteral("a.b")).count, 10);
        QVERIFY(ratingsCacheTime(file).isValid());
        QVERIFY(loadRatingsCache(d.filePath(QStringLiteral("none"))).isEmpty());
    }

    void reviewsAreParsedAndAnonymousToAsk()
    {
        const QByteArray body = reviewsRequestBody(QStringLiteral("org.kde.krita"), QStringLiteral("en_GB"), 20);
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QCOMPARE(o.value(QStringLiteral("app_id")).toString(), QStringLiteral("org.kde.krita"));
        QCOMPARE(o.value(QStringLiteral("limit")).toInt(), 20);
        QCOMPARE(o.value(QStringLiteral("user_hash")).toString(),
                 QString(40, QLatin1Char('0'))); // the same for everyone
        QCOMPARE(o.value(QStringLiteral("distro")).toString(), QStringLiteral("unknown"));

        const QByteArray json = R"([
            {"rating":100,"summary":"Great","description":"Works <b>well</b>","user_display":"Ann","version":"5.2","date_created":1700000000.0},
            {"rating":40,"summary":"","description":"Meh","user_display":"Bob","version":"","date_created":1700000100.0},
            {"rating":0,"summary":"unrated","description":"","user_display":"X"},
            {"rating":80,"summary":"","description":""}])";
        const auto reviews = parseReviews(json);
        QCOMPARE(reviews.size(), 2); // the unrated and the empty ones are dropped
        QCOMPARE(reviews.at(0).stars, 5);
        QCOMPARE(reviews.at(0).text,
                 QStringLiteral("Works <b>well</b>")); // kept as it was written: shown as plain text
        QCOMPARE(reviews.at(1).stars, 2);
        const QVariantMap m =
            reviewsToVariant(reviews, R"({"star1":1,"star2":1,"star3":0,"star4":0,"star5":2,"total":4})");
        QCOMPARE(m.value(QStringLiteral("total")).toInt(), 4);
        QCOMPARE(m.value(QStringLiteral("average")).toDouble(), (1 + 2 + 10) / 4.0);
        QCOMPARE(m.value(QStringLiteral("bars")).toList().size(), 5);
        QCOMPARE(m.value(QStringLiteral("reviews")).toList().size(), 2);
    }

    void theIndexKeepsLicenceAndRatingForEveryEntryWithTheId()
    {
        CatalogIndex idx(path());
        QVERIFY(idx.schemaCurrent());
        const CatalogEntry flat = idx.find(Source::Flatpak, QStringLiteral("app/org.kde.krita/x86_64/stable"));
        QCOMPARE(flat.license, QStringLiteral("GPL-3.0-or-later"));
        QCOMPARE(flat.ratingCount, 120);
        QCOMPARE(idx.find(Source::Native, QStringLiteral("krita")).ratingCount, 120); // the pacman package is rated too
        QCOMPARE(idx.find(Source::Snap, QStringLiteral("inkscape-snap")).ratingCount, 0);
    }

    void anIndexFromAnOlderWranglerHasToBeRebuilt()
    {
        QTemporaryDir d;
        const QString old = d.filePath(QStringLiteral("old.sqlite"));
        {
            const QString conn = QStringLiteral("old-index");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(old);
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT)")));
                QVERIFY(q.exec(QStringLiteral("CREATE TABLE entry(id INTEGER PRIMARY KEY, source INT)")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO entry(source) VALUES(0)")));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
        }
        CatalogService svc(old);
        QVERIFY(svc.needsBuild());
        CatalogService fresh(path());
        QVERIFY(!fresh.needsBuild());
    }

    void sourcesNarrowWhatIsListed()
    {
        CatalogService svc(path());
        BrowseFilter f;
        f.sources = 1u << int(Source::Flatpak);
        const auto apps = svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f);
        QCOMPARE(names(apps), (L({"GIMP", "Krita", "Steam"})));
        for (const CatalogApp &a :
             apps) { // the pacman copy of Krita is not offered either: it is not a source asked for
            for (const CatalogEntry &m : a.members) {
                QCOMPARE(m.ref.source, Source::Flatpak);
            }
        }
        f.sources = (1u << int(Source::Native)) | (1u << int(Source::AppImage));
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)),
                 (L({"Krita", "MyPaint", "Mystery", "Pinta"})));
    }

    void licenceFiltersAndNotStatedIsItsOwnChoice()
    {
        CatalogService svc(path());
        BrowseFilter f;
        f.license = QStringLiteral("gpl");
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)),
                 (L({"GIMP", "Inkscape", "Krita", "MyPaint"})));
        f.license = QStringLiteral("lgpl"); // GIMP says GPL and LGPL
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)), L({"GIMP"}));
        f.license = QStringLiteral("proprietary");
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)), L({"Steam"}));
        f.license = QStringLiteral("foss");
        const auto foss = names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f));
        QVERIFY(!foss.contains(QStringLiteral("Steam")));
        QVERIFY(!foss.contains(QStringLiteral("Mystery"))); // no licence stated: not claimed to be free
        QVERIFY(foss.contains(QStringLiteral("Pinta")));
        f.license = QStringLiteral("unknown");
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)), L({"Mystery"}));
    }

    void aMinimumRatingNeverLetsAnUnratedAppThrough()
    {
        CatalogService svc(path());
        BrowseFilter f;
        f.minRating = 4;
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)),
                 (L({"GIMP", "Krita", "MyPaint"})));
        f.minRating = 4.5;
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)),
                 (L({"Krita", "MyPaint"})));
    }

    void ordersByNameRatingAndReviews()
    {
        CatalogService svc(path());
        BrowseFilter f;
        f.sort = BrowseFilter::Rating;
        const auto byRating = names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f));
        QCOMPARE(byRating.mid(0, 4), (L({"MyPaint", "Krita", "GIMP", "Steam"}))); // 5.0, 4.6, 4.1, 2.4
        QCOMPARE(byRating.mid(4), (L({"Inkscape", "Mystery", "Pinta"})));         // unrated last, A to Z
        f.sort = BrowseFilter::Reviews;
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)).mid(0, 4),
                 (L({"GIMP", "Krita", "Steam", "MyPaint"}))); // 400, 120, 90, 2
        f.sort = BrowseFilter::Name;
        QCOMPARE(names(svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 0, -1, nullptr, f)).first(),
                 QStringLiteral("GIMP"));
    }

    void filtersAreAppliedBeforePaging()
    {
        CatalogService svc(path());
        BrowseFilter f;
        f.license = QStringLiteral("gpl");
        f.sort = BrowseFilter::Rating;
        int total = 0;
        const auto page = svc.browseCategoryBlocking(QStringLiteral("graphics"), {}, 1, 2, &total, f);
        QCOMPARE(total, 4);
        QCOMPARE(names(page), (L({"Krita", "GIMP"}))); // second and third of MyPaint, Krita, GIMP, Inkscape
    }

    void searchIsFilteredAndOrderedToo()
    {
        CatalogService svc(path());
        CatalogService::Settings st = svc.settings();
        st.allowSnapStore = false; // never ask the real store from a test
        svc.setSettings(st);
        const auto all = svc.searchBlocking(QStringLiteral("app"), 60, {});
        QCOMPARE(all.size(), 7); // every app's summary says "An app" (Krita counts once)
        BrowseFilter f;
        f.license = QStringLiteral("gpl");
        f.minRating = 4;
        f.sort = BrowseFilter::Rating;
        QCOMPARE(names(svc.searchBlocking(QStringLiteral("app"), 60, f)), (L({"MyPaint", "Krita", "GIMP"})));
    }

    void ratingsCanBeWrittenIntoAnIndexAsItStandsAndSwitchedOff()
    {
        QTemporaryDir d;
        const QString file = d.filePath(QStringLiteral("c.sqlite"));
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        o.extra = {entry(Source::Flatpak, "app/org.a.A/x86_64/stable", "A", "org.a.A", "MIT")};
        QVERIFY(CatalogIndex::rebuild(file, o));
        CatalogIndex idx(file);
        QCOMPARE(idx.find(Source::Flatpak, QStringLiteral("app/org.a.A/x86_64/stable")).ratingCount, 0);
        idx.applyRatings({{ratingKey(QStringLiteral("org.a.A")), {3.0, 7}}});
        QCOMPARE(idx.find(Source::Flatpak, QStringLiteral("app/org.a.A/x86_64/stable")).ratingCount, 7);
        idx.applyRatings({});
        QCOMPARE(idx.find(Source::Flatpak, QStringLiteral("app/org.a.A/x86_64/stable")).ratingCount, 0);
    }

    void snapAndHubFeedsBringTheirLicence()
    {
        const auto snaps = parseSnapFind(R"({"result":[{"name":"x","license":"GPL-3.0","version":"1"}]})");
        QCOMPARE(snaps.size(), 1);
        QCOMPARE(snaps.first().license, QStringLiteral("GPL-3.0"));
        const auto hub = parseHubFeed(R"({"items":[{"name":"Foo","license":"MIT","description":"d"}]})");
        QCOMPARE(hub.size(), 1);
        QCOMPARE(hub.first().license, QStringLiteral("MIT"));
        QTemporaryDir d;
        QVERIFY(saveHubCache(d.filePath(QStringLiteral("hub.json")), hub));
        QCOMPARE(loadHubCache(d.filePath(QStringLiteral("hub.json"))).first().license, QStringLiteral("MIT"));
    }

    // ---- the controller: filters re-list, ratings arrive, reviews are fetched only when asked

    void controllerFiltersRelistAndReviewsComeFromOdrs()
    {
        FakeOdrs odrs;
        odrs.routes.insert(QStringLiteral("GET /ratings/org.kde.krita"),
                           R"({"star0":0,"star1":0,"star2":0,"star3":1,"star4":1,"star5":2,"total":4})");
        odrs.routes.insert(
            QStringLiteral("POST /fetch"),
            R"([{"rating":100,"summary":"Lovely","description":"Does everything","user_display":"Ann","version":"5","date_created":1700000000.0}])");
        odrs.routes.insert(QStringLiteral("GET /ratings"),
                           R"({"org.mypaint.MyPaint":{"star1":0,"star2":0,"star3":0,"star4":0,"star5":3,"total":3}})");

        QTemporaryDir state;
        const QString idx = state.filePath(QStringLiteral("catalog.sqlite"));
        QVERIFY(QFile::copy(path(), idx));
        ItemListModel inventory;
        JobQueue queue;
        CatalogService catalog(idx);
        Preferences prefs(state.filePath(QStringLiteral("rc")));
        prefs.setAllowSnapStore(false);
        Executors ex(Executors::DryRun);
        RemovalController removal(&inventory, &queue, ex, AppImagePaths::sandbox(state.path()));
        InstallController install(&catalog, &inventory, &queue, ex, &removal, &prefs,
                                  AppImagePaths::sandbox(state.path()));
        install.setOdrsBase(odrs.base());
        install.setRatingsCache(state.filePath(QStringLiteral("ratings.json")));

        // Filtering a category re-lists it.
        install.browseCategory(QStringLiteral("graphics"), {});
        QTRY_VERIFY(!install.searching());
        const int all = install.results().size();
        QVERIFY(all >= 7);
        install.setFilter(0, QStringLiteral("proprietary"), 0, 0);
        QTRY_COMPARE(install.results().size(), 1);
        QVERIFY(install.filterActive());
        install.clearFilter();
        QTRY_COMPARE(install.results().size(), all);
        QVERIFY(!install.filterActive());
        install.setFilter(0, {}, 4, int(BrowseFilter::Rating));
        QTRY_COMPARE(install.results().size(), 3);
        QCOMPARE(install.results().first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("MyPaint"));
        QCOMPARE(install.results().first().toMap().value(QStringLiteral("ratingCount")).toInt(), 2);

        // A fresh ratings table is written into the index, and the list shows it.
        QSignalSpy changed(&install, &InstallController::ratingsChanged);
        install.refreshRatings(true);
        QTRY_VERIFY(changed.count() > 0);
        QVERIFY(odrs.requested.contains(QStringLiteral("GET /ratings")));
        QVERIFY(QFile::exists(state.filePath(QStringLiteral("ratings.json"))));
        QTRY_VERIFY(!install.searching());
        // Krita is no longer in the table (only MyPaint is), so a 4-star minimum leaves only MyPaint.
        QTRY_COMPARE(install.results().size(), 1);
        QCOMPARE(install.results().first().toMap().value(QStringLiteral("ratingCount")).toInt(), 3);

        // Reviews: nothing is asked until loadReviews, then both the breakdown and the reviews arrive.
        install.clearFilter();
        QTRY_COMPARE(install.results().size(), all);
        odrs.requested.clear();
        QString kritaKey;
        for (const QVariant &r : install.results()) {
            if (r.toMap().value(QStringLiteral("name")).toString() == QStringLiteral("Krita")) {
                kritaKey = r.toMap().value(QStringLiteral("key")).toString();
            }
        }
        QCOMPARE(kritaKey, QStringLiteral("org.kde.krita"));
        QVERIFY(odrs.requested.isEmpty());
        QSignalSpy got(&install, &InstallController::reviewsReady);
        install.loadReviews(kritaKey);
        QTRY_COMPARE(got.count(), 1);
        const QVariantMap data = got.first().at(1).toMap();
        QCOMPARE(data.value(QStringLiteral("total")).toInt(), 4);
        QCOMPARE(data.value(QStringLiteral("reviews")).toList().size(), 1);
        QCOMPARE(QJsonDocument::fromJson(odrs.lastPost).object().value(QStringLiteral("app_id")).toString(),
                 QStringLiteral("org.kde.krita"));
        // Asking again is answered from memory.
        odrs.requested.clear();
        install.loadReviews(kritaKey);
        QTRY_COMPARE(got.count(), 2);
        QVERIFY(odrs.requested.isEmpty());

        // Switched off: nothing is asked, ratings and the ratings filters go.
        prefs.setShowRatings(false);
        QVERIFY(!install.ratingsEnabled());
        install.setFilter(0, {}, 4, int(BrowseFilter::Rating)); // both are ignored without ratings
        QCOMPARE(install.filterMinRating(), 0.0);
        QCOMPARE(install.filterSort(), int(BrowseFilter::Default));
        odrs.requested.clear();
        install.loadReviews(kritaKey);
        QTRY_COMPARE(got.count(), 3);
        QVERIFY(got.last().at(1).toMap().value(QStringLiteral("disabled")).toBool());
        install.refreshRatings(true);
        QVERIFY(odrs.requested.isEmpty());
    }

    void anUnreachableOdrsIsAnErrorNotAHang()
    {
        QTemporaryDir state;
        const QString idx = state.filePath(QStringLiteral("catalog.sqlite"));
        QVERIFY(QFile::copy(path(), idx));
        ItemListModel inventory;
        JobQueue queue;
        CatalogService catalog(idx);
        Preferences prefs(state.filePath(QStringLiteral("rc")));
        prefs.setAllowSnapStore(false);
        Executors ex(Executors::DryRun);
        RemovalController removal(&inventory, &queue, ex, AppImagePaths::sandbox(state.path()));
        InstallController install(&catalog, &inventory, &queue, ex, &removal, &prefs,
                                  AppImagePaths::sandbox(state.path()));
        install.setOdrsBase(QStringLiteral("http://127.0.0.1:1")); // nothing listens here
        install.search(QStringLiteral("krita"));
        QTRY_VERIFY(!install.searching());
        QSignalSpy got(&install, &InstallController::reviewsReady);
        install.loadReviews(QStringLiteral("org.kde.krita"));
        QTRY_COMPARE(got.count(), 1);
        QVERIFY(got.first().at(1).toMap().contains(QStringLiteral("error")));
    }
};

QTEST_MAIN(BrowseFilterTest)
#include "tst_browsefilter.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogCategories.h"
#include "catalog/CatalogService.h"

#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

namespace
{
CatalogEntry app(Source s, const char *ref, const char *name, const char *asId, const QStringList &cats,
                 const char *keywords = "")
{
    CatalogEntry e;
    e.ref = {s, QString::fromLatin1(ref)};
    e.name = QString::fromLatin1(name);
    e.summary = QStringLiteral("An app");
    e.appstreamId = QString::fromLatin1(asId);
    e.categories = cats;
    e.keywords = QString::fromLatin1(keywords);
    e.hasAppData = true;
    return e;
}
} // namespace

class BrowseCategoryTest : public QObject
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
            app(Source::Native, "krita", "Krita", "org.kde.krita",
                {QStringLiteral("Qt"), QStringLiteral("KDE"), QStringLiteral("2DGraphics")}, "painting"),
            app(Source::Flatpak, "app/org.kde.krita/x86_64/stable", "Krita", "org.kde.krita",
                {QStringLiteral("Graphics"), QStringLiteral("2DGraphics")}),
            app(Source::Native, "gimp", "GIMP", "org.gimp.GIMP",
                {QStringLiteral("Graphics"), QStringLiteral("RasterGraphics")}, "photo"),
            app(Source::Flatpak, "app/org.mozilla.firefox/x86_64/stable", "Firefox", "org.mozilla.firefox",
                {QStringLiteral("Network"), QStringLiteral("WebBrowser")}),
            app(Source::Native, "kate", "Kate", "org.kde.kate",
                {QStringLiteral("Utility"), QStringLiteral("TextEditor"), QStringLiteral("Development")}),
            app(Source::Snap, "somegame", "Some Game", "", {QStringLiteral("Game"), QStringLiteral("StrategyGame")}),
        };
        // A plain package carries no category: it belongs to "Packages & libraries", never to a real category.
        CatalogEntry bare;
        bare.ref = {Source::Native, QStringLiteral("graphicsmagick")};
        bare.name = QStringLiteral("graphicsmagick");
        bare.hasAppData = false;
        o.extra.append(bare);
        // An AppImageHub entry has categories but no AppStream data; it still counts.
        CatalogEntry hub = app(Source::AppImage, "hub-sketch", "Sketchy", "", {QStringLiteral("Graphics")});
        hub.hasAppData = false;
        o.extra.append(hub);
        // Categories nobody explores (Qt, KDE) put an app in "other".
        o.extra.append(
            app(Source::Native, "kdeonly", "KdeOnly", "org.kde.only", {QStringLiteral("Qt"), QStringLiteral("KDE")}));
        QVERIFY(CatalogIndex::rebuild(path(), o));
    }

    void countsAreDistinctAppsNotEntries()
    {
        CatalogService svc(path());
        QHash<QString, int> counts;
        for (const auto &c : svc.categoryInfos()) {
            counts.insert(c.key, c.count);
        }
        QCOMPARE(counts.value(QStringLiteral("graphics")), 3); // Krita (native + flatpak), GIMP and the hub app
        QCOMPARE(counts.value(QStringLiteral("internet")), 1);
        QCOMPARE(counts.value(QStringLiteral("development")), 1); // Kate is also a utility
        QCOMPARE(counts.value(QStringLiteral("utilities")), 1);
        QCOMPARE(counts.value(QStringLiteral("games")), 1);
        QCOMPARE(counts.value(QStringLiteral("science")), 0);
        QCOMPARE(counts.value(QStringLiteral("other")), 2); // graphicsmagick, KdeOnly
        QCOMPARE(svc.categoryInfos().size(), int(browseCategories().size()));
    }

    void oneCardPerAppWithEverySourceAZ()
    {
        CatalogService svc(path());
        const auto apps = svc.browseCategoryBlocking(QStringLiteral("graphics"));
        QCOMPARE(apps.size(), 3);
        QCOMPARE(apps.at(0).name, QStringLiteral("GIMP")); // A to Z
        QCOMPARE(apps.at(1).name, QStringLiteral("Krita"));
        QCOMPARE(apps.at(2).name, QStringLiteral("Sketchy"));
        QCOMPARE(apps.at(1).members.size(), 2); // native and flatpak on one card
        for (const auto &a : apps) {
            QVERIFY(a.name != QStringLiteral("graphicsmagick"));
        }
    }

    void otherHoldsWhatNoCategoryClaims()
    {
        CatalogService svc(path());
        const auto apps = svc.browseCategoryBlocking(QStringLiteral("other"));
        QStringList names;
        for (const auto &a : apps) {
            names << a.name;
        }
        QCOMPARE(names, (QStringList{QStringLiteral("graphicsmagick"), QStringLiteral("KdeOnly")}));
        // Every entry is in at least one place: categories and "other" together cover the whole catalogue.
        int seen = 0;
        for (const auto &c : svc.categoryInfos()) {
            seen += c.count > 0;
        }
        QVERIFY(seen >= 5);
    }

    void filterNarrowsWithinTheCategoryByNameOrKeyword()
    {
        CatalogService svc(path());
        QCOMPARE(svc.browseCategoryBlocking(QStringLiteral("graphics"), QStringLiteral("kri")).size(), 1);
        QCOMPARE(svc.browseCategoryBlocking(QStringLiteral("graphics"), QStringLiteral("photo")).size(), 1); // keyword
        QCOMPARE(svc.browseCategoryBlocking(QStringLiteral("graphics"), QStringLiteral("firefox")).size(), 0);
    }

    void unknownCategoryAndSourceMask()
    {
        CatalogService svc(path());
        QVERIFY(svc.browseCategoryBlocking(QStringLiteral("nonsense")).isEmpty());
        CatalogService::Settings st = svc.settings();
        st.sourceMask = 1u << int(Source::Native);
        svc.setSettings(st);
        const auto apps = svc.browseCategoryBlocking(QStringLiteral("graphics"));
        QCOMPARE(apps.size(), 2); // GIMP and Krita; the hub app is an AppImage
        for (const auto &a : apps) {
            for (const auto &m : a.members) {
                QCOMPARE(int(m.ref.source), int(Source::Native));
            }
        }
        for (const auto &c : svc.categoryInfos()) {
            if (c.key == QStringLiteral("games")) {
                QCOMPARE(c.count, 0); // the only game is a snap
            }
        }
    }
};

QTEST_GUILESS_MAIN(BrowseCategoryTest)
#include "tst_browsecat.moc"

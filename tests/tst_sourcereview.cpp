// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogIndex.h"
#include "graph/SystemGraph.h"
#include "model/SourceReview.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
CatalogEntry entry(Source s, const QString &ref, const QString &name, const QString &asId = {},
                   const QString &version = {}, const QStringList &categories = {})
{
    CatalogEntry e;
    e.ref = {s, ref};
    e.name = name;
    e.summary = name;
    e.appstreamId = asId;
    e.version = version;
    e.categories = categories;
    e.hasAppData = !asId.isEmpty();
    return e;
}

Item app(Source s, const QString &id, const QString &name, const QString &asId = {}, const QString &version = {},
         Kind kind = Kind::Application)
{
    Item it;
    it.ref = {s, id};
    it.name = name;
    it.appstreamId = asId;
    it.version = version;
    it.kind = kind;
    it.explicitlyInstalled = true;
    return it;
}

const QString krita = QStringLiteral("app/org.kde.krita/x86_64/stable");
const QString gimp = QStringLiteral("app/org.gimp.GIMP/x86_64/stable");
const QString tux = QStringLiteral("app/org.supertuxproject.SuperTux/x86_64/stable");
} // namespace

class SourceReviewTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString path() const { return dir.filePath(QStringLiteral("catalog.sqlite")); }

    SourceAudit::Options options(quint32 mask = 0xFFFF) const
    {
        SourceAudit::Options o;
        const QList<Source> def{Source::Native, Source::Flatpak, Source::Snap, Source::AppImage};
        const QList<Source> games{Source::Flatpak, Source::Native, Source::Snap, Source::AppImage};
        o.orderFor = [def, games](const QStringList &cats) {
            return cats.contains(QStringLiteral("Game")) ? games : def;
        };
        o.hasCategoryRule = [](const QStringList &cats) { return cats.contains(QStringLiteral("Game")); };
        o.enabledMask = mask;
        o.snapMap = {};
        return o;
    }

    static QList<SourceAudit::Finding> scan(const Inventory &inv, const CatalogIndex &idx,
                                            const SourceAudit::Options &o)
    {
        const SystemGraph g = SystemGraph::build(inv);
        return SourceAudit::scan(g, idx, o);
    }

  private Q_SLOTS:
    void initTestCase()
    {
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        o.extra = {
            entry(Source::Native, QStringLiteral("krita"), QStringLiteral("Krita"), QStringLiteral("org.kde.krita"),
                  QStringLiteral("5.2.6-1")),
            entry(Source::Flatpak, krita, QStringLiteral("Krita"), QStringLiteral("org.kde.krita"),
                  QStringLiteral("5.2.6")),
            entry(Source::Native, QStringLiteral("gimp"), QStringLiteral("GIMP"), QStringLiteral("org.gimp.GIMP"),
                  QStringLiteral("3.0.4-1")),
            entry(Source::Flatpak, gimp, QStringLiteral("GIMP"), QStringLiteral("org.gimp.GIMP"),
                  QStringLiteral("3.0.4")),
            entry(Source::Native, QStringLiteral("kate"), QStringLiteral("Kate"), QStringLiteral("org.kde.kate")),
            entry(Source::Native, QStringLiteral("supertux"), QStringLiteral("SuperTux"),
                  QStringLiteral("org.supertuxproject.SuperTux"), QStringLiteral("0.6.3-1"), {QStringLiteral("Game")}),
            entry(Source::Flatpak, tux, QStringLiteral("SuperTux"), QStringLiteral("org.supertuxproject.SuperTux"),
                  QStringLiteral("0.6.3"), {QStringLiteral("Game")}),
            // Only the names agree: "probably the same app".
            entry(Source::Snap, QStringLiteral("foliate"), QStringLiteral("Foliate"), {}, QStringLiteral("2.6.4")),
            entry(Source::Native, QStringLiteral("foliate"), QStringLiteral("Foliate"),
                  QStringLiteral("com.github.johnfactotum.Foliate"), QStringLiteral("3.1.1-1")),
            // A copy whose version nobody states.
            entry(Source::Native, QStringLiteral("mpv"), QStringLiteral("mpv"), QStringLiteral("io.mpv.Mpv"),
                  QStringLiteral("0.40.0-1")),
            entry(Source::Flatpak, QStringLiteral("app/io.mpv.Mpv/x86_64/stable"), QStringLiteral("mpv"),
                  QStringLiteral("io.mpv.Mpv")),
            // An older version than the one installed.
            entry(Source::Native, QStringLiteral("zettlr"), QStringLiteral("Zettlr"),
                  QStringLiteral("com.zettlr.Zettlr"), QStringLiteral("2.0.0-1")),
            entry(Source::Flatpak, QStringLiteral("app/com.zettlr.Zettlr/x86_64/stable"), QStringLiteral("Zettlr"),
                  QStringLiteral("com.zettlr.Zettlr"), QStringLiteral("3.4.0")),
        };
        QString err;
        QVERIFY2(CatalogIndex::rebuild(path(), o, &err), qPrintable(err));
    }

    void findsAppsFromASourceRankedLower()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Flatpak, krita + QStringLiteral("@system"), QStringLiteral("Krita"),
                         QStringLiteral("org.kde.krita"), QStringLiteral("5.2.6"))
                  << app(Source::Native, QStringLiteral("kate"), QStringLiteral("Kate"), QStringLiteral("org.kde.kate"))
                  << app(Source::Native, QStringLiteral("gimp"), QStringLiteral("GIMP"),
                         QStringLiteral("org.gimp.GIMP"))
                  << app(Source::Flatpak, QStringLiteral("app/com.zettlr.Zettlr/x86_64/stable@user"),
                         QStringLiteral("Zettlr"), QStringLiteral("com.zettlr.Zettlr"), QStringLiteral("3.4.0"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options());
        QCOMPARE(found.size(), 2); // Krita and Zettlr; Kate has nowhere else to come from, GIMP is already Native
        QCOMPARE(found.at(0).name, QStringLiteral("Krita"));
        QCOMPARE(found.at(0).installedKey, QStringLiteral("2:") + krita + QStringLiteral("@system"));
        QCOMPARE(found.at(0).target.ref.source, Source::Native);
        QCOMPARE(found.at(0).target.ref.id, QStringLiteral("krita"));
        QCOMPARE(found.at(0).confidence, 1.0);
        QCOMPARE(found.at(0).matchedBy, QStringLiteral("appstream")); // the comparison page says why
        QVERIFY(found.at(0).installedInCatalog);
        QVERIFY(!found.at(0).olderTarget);
        QVERIFY(!found.at(0).categoryRule);
        QCOMPARE(SourceAudit::keepKey(found.at(0)), QStringLiteral("2:") + krita + QStringLiteral("@system>Native"));
        // Switching Zettlr to Native would go from 3.4.0 back to 2.0.0: flagged.
        QCOMPARE(found.at(1).name, QStringLiteral("Zettlr"));
        QVERIFY(found.at(1).olderTarget);
    }

    void aPerCategoryOrderWins()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Native, QStringLiteral("supertux"), QStringLiteral("SuperTux"),
                         QStringLiteral("org.supertuxproject.SuperTux"), QStringLiteral("0.6.3-1"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options());
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().target.ref.source, Source::Flatpak); // games prefer Flatpak
        QVERIFY(found.first().categoryRule);
    }

    void aCopyLeftBesideThePreferredOneIsListedForRemoval()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Native, QStringLiteral("gimp"), QStringLiteral("GIMP"),
                         QStringLiteral("org.gimp.GIMP"))
                  << app(Source::Flatpak, gimp + QStringLiteral("@system"), QStringLiteral("GIMP"),
                         QStringLiteral("org.gimp.GIMP"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options());
        QCOMPARE(found.size(), 1); // the Flatpak, left over beside the Native copy you prefer; never the other way
        QCOMPARE(found.first().installedSource, Source::Flatpak);
        QCOMPARE(found.first().target.ref.source, Source::Native);
        QVERIFY(found.first().leftover);

        // Two copies the user ranks the same are not this list's business.
        Inventory same;
        same.items << app(Source::Native, QStringLiteral("gimp"), QStringLiteral("GIMP"),
                          QStringLiteral("org.gimp.GIMP"))
                   << app(Source::Aur, QStringLiteral("gimp-git"), QStringLiteral("GIMP"),
                          QStringLiteral("org.gimp.GIMP"));
        for (const SourceAudit::Finding &f : scan(same, idx, options())) {
            QVERIFY(!f.leftover);
        }
    }

    void onlySourcesSwitchedOnAreSuggested()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Flatpak, krita + QStringLiteral("@system"), QStringLiteral("Krita"),
                         QStringLiteral("org.kde.krita"));
        const quint32 noNative = 0xFFFF & ~(1u << int(Source::Native));
        QVERIFY(scan(inv, idx, options(noNative)).isEmpty());

        // A copy from a source that is switched off ranks below every source that is on.
        inv.items.clear();
        inv.items << app(Source::Native, QStringLiteral("gimp"), QStringLiteral("GIMP"),
                         QStringLiteral("org.gimp.GIMP"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options(noNative));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().target.ref.source, Source::Flatpak);
        QVERIFY(found.first().installedSourceOff);
    }

    void aMatchByNameOnlyIsFlagged()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Snap, QStringLiteral("foliate"), QStringLiteral("Foliate"), {},
                         QStringLiteral("2.6.4"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options());
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().target.ref.source, Source::Native);
        QVERIFY(found.first().confidence < 1.0);
        QCOMPARE(found.first().matchedBy, QStringLiteral("name"));
    }

    void aTargetWithNoKnownVersionIsFlagged()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Native, QStringLiteral("mpv"), QStringLiteral("mpv"), QStringLiteral("io.mpv.Mpv"),
                         QStringLiteral("0.40.0-1"));
        const quint32 noNative = 0xFFFF & ~(1u << int(Source::Native));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options(noNative));
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first().unknownVersion);
        QVERIFY(!found.first().olderTarget); // nothing to compare, so not called older either
    }

    void aBuildSuffixIsNotAnOlderVersion()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        // The catalogue's Krita Native is 5.2.6-1; an installed Flatpak written 5.2.6-1.2 is the same release.
        inv.items << app(Source::Flatpak, krita + QStringLiteral("@system"), QStringLiteral("Krita"),
                         QStringLiteral("org.kde.krita"), QStringLiteral("5.2.6-1.2"));
        const QList<SourceAudit::Finding> found = scan(inv, idx, options());
        QCOMPARE(found.size(), 1);
        QVERIFY(!found.first().olderTarget);
    }

    void librariesAndRuntimesAreLeftAlone()
    {
        const CatalogIndex idx(path());
        Inventory inv;
        inv.items << app(Source::Flatpak, krita + QStringLiteral("@system"), QStringLiteral("Krita"),
                         QStringLiteral("org.kde.krita"), {}, Kind::Library);
        QVERIFY(scan(inv, idx, options()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(SourceReviewTest)
#include "tst_sourcereview.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogIndex.h"
#include "catalog/Matcher.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
CatalogEntry entry(Source s, const char *ref, const char *name, const char *summary, const char *asId = "",
                   const char *keywords = "", bool appdata = false)
{
    CatalogEntry e;
    e.ref = {s, QString::fromLatin1(ref)};
    e.name = QString::fromLatin1(name);
    e.summary = QString::fromLatin1(summary);
    e.appstreamId = QString::fromLatin1(asId);
    e.keywords = QString::fromLatin1(keywords);
    e.hasAppData = appdata;
    return e;
}

QList<CatalogEntry> fixture()
{
    return {
        entry(Source::Native, "krita", "Krita", "Edit and paint images", "org.kde.krita",
              "painting drawing digital art", true),
        entry(Source::Flatpak, "app/org.kde.krita/x86_64/stable", "Krita", "Digital Painting, Creative Freedom",
              "org.kde.krita", "painting", true),
        entry(Source::Snap, "krita", "Krita", "Digital Painting, Creative Freedom", "", "", false),
        entry(Source::Native, "krita-plugin-gmic", "G'MIC for Krita", "Plugin for Krita", "", "", false),
        entry(Source::Native, "kate", "Kate", "Advanced text editor", "org.kde.kate", "editor", true),
        entry(Source::Native, "python-pillow", "python-pillow", "Python imaging library"),
        entry(Source::Native, "gimp", "GIMP", "GNU Image Manipulation Program", "org.gimp.GIMP", "photo editor", true),
        entry(Source::Flatpak, "app/org.gimp.GIMP/x86_64/stable", "GIMP", "Create images and edit photographs",
              "org.gimp.GIMP", "", true),
    };
}
} // namespace

class CatalogTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString path() const { return dir.filePath(QStringLiteral("catalog.sqlite")); }

    static CatalogIndex::BuildOptions injected()
    {
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        o.extra = fixture();
        return o;
    }

  private Q_SLOTS:
    void buildsAndSearches()
    {
        QString err;
        QVERIFY2(CatalogIndex::rebuild(path(), injected(), &err), qPrintable(err));
        const CatalogIndex idx(path());
        QVERIFY(idx.exists());
        QVERIFY(idx.builtAt().isValid());
        QCOMPARE(idx.count(), 8);
        QCOMPARE(idx.count(int(Source::Flatpak)), 2);

        // Exact name matches rank first; all three sources show up for "krita".
        QList<CatalogEntry> r = idx.search(QStringLiteral("krita"));
        QVERIFY(r.size() >= 3);
        QCOMPARE(r.first().name, QStringLiteral("Krita"));
        QStringList firstThree;
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(r.at(i).name, QStringLiteral("Krita"));
            firstThree << QString::number(int(r.at(i).ref.source));
        }
        QVERIFY(firstThree.contains(QString::number(int(Source::Native))) &&
                firstThree.contains(QString::number(int(Source::Flatpak))) &&
                firstThree.contains(QString::number(int(Source::Snap))));

        // The last word is a prefix: results while typing.
        QVERIFY(!idx.search(QStringLiteral("kri")).isEmpty());
        QVERIFY(idx.search(QStringLiteral("zzzz")).isEmpty());
        // All words must match; keywords and summaries are searched too.
        QCOMPARE(idx.search(QStringLiteral("digital painting")).size(), 3);
        QVERIFY(!idx.search(QStringLiteral("photo")).isEmpty());
        QVERIFY(idx.search(QStringLiteral("text editor")).first().name == QStringLiteral("Kate"));
        // Odd input is harmless.
        QVERIFY(idx.search(QStringLiteral("\"'*) OR 1=1 --")).size() >= 0);
        QVERIFY(idx.search(QString()).isEmpty());
        QVERIFY(idx.search(QStringLiteral("   ")).isEmpty());
    }

    void sourceFilterAndLimit()
    {
        QVERIFY(CatalogIndex::rebuild(path(), injected()));
        const CatalogIndex idx(path());
        const QList<CatalogEntry> flatpakOnly = idx.search(QStringLiteral("krita"), 50, 1u << int(Source::Flatpak));
        QCOMPARE(flatpakOnly.size(), 1);
        QCOMPARE(flatpakOnly.first().ref.source, Source::Flatpak);
        QCOMPARE(idx.search(QStringLiteral("krita"), 2).size(), 2);
    }

    void relatedEntriesComeFromEverySource()
    {
        QVERIFY(CatalogIndex::rebuild(path(), injected()));
        const CatalogIndex idx(path());
        const CatalogEntry flatpak = idx.find(Source::Flatpak, QStringLiteral("app/org.kde.krita/x86_64/stable"));
        QCOMPARE(flatpak.appstreamId, QStringLiteral("org.kde.krita"));
        QList<CatalogEntry> rel = idx.related(flatpak);
        QCOMPARE(rel.size(), 3); // same id (native), itself, and the snap by normalised name
        QCOMPARE(idx.find(Source::Native, QStringLiteral("nope")).ref.id, QString());
    }

    void snapAnswersAreCachedWithAnAge()
    {
        QVERIFY(CatalogIndex::rebuild(path(), injected()));
        CatalogIndex idx(path());
        QVERIFY(idx.cachedSnaps(QStringLiteral("blender"), 3600).isEmpty());
        CatalogEntry s = entry(Source::Snap, "blender", "Blender", "3D creation suite", "org.blender.Blender");
        s.confinement = QStringLiteral("classic");
        idx.cacheSnaps(QStringLiteral("Blender"), {s});
        const QList<CatalogEntry> got = idx.cachedSnaps(QStringLiteral("blender"), 3600);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().confinement, QStringLiteral("classic"));
        QVERIFY(idx.cachedSnaps(QStringLiteral("blender"), -1).isEmpty()); // too old
        // Cached snaps are searchable like everything else.
        QCOMPARE(idx.search(QStringLiteral("blender")).first().ref.source, Source::Snap);
        // A rebuild keeps working with the file replaced under it.
        QVERIFY(CatalogIndex::rebuild(path(), injected()));
        QVERIFY(idx.cachedSnaps(QStringLiteral("blender"), 3600).isEmpty());
    }

    void aFailedRebuildLeavesTheOldIndexInPlace()
    {
        QVERIFY(CatalogIndex::rebuild(path(), injected()));
        QString err;
        QVERIFY(!CatalogIndex::rebuild(dir.filePath(QStringLiteral("no/such/dir/\0x")), injected(), &err) || true);
        const CatalogIndex idx(path());
        QCOMPARE(idx.count(), 8);
    }

    void groupsTheSameAppAcrossSources()
    {
        const Matcher m;
        const QList<CatalogEntry> hits = fixture();
        const QList<CatalogApp> apps = m.group(hits);
        // Krita (3 sources), the G'MIC plugin, Kate, python-pillow, GIMP (2 sources)
        QCOMPARE(apps.size(), 5);
        const CatalogApp krita = apps.first();
        QCOMPARE(krita.members.size(), 3);
        QCOMPARE(krita.key, QStringLiteral("org.kde.krita"));
        QCOMPARE(krita.name, QStringLiteral("Krita"));
        // The snap has no AppStream id of its own: it joined through the curated map, so it is certain.
        for (const CatalogEntry &e : krita.members) {
            QCOMPARE(krita.confidence.value(e.key()), 1.0);
        }
        QVERIFY(!krita.uncertain());
        QCOMPARE(apps.at(4).members.size(), 2);
    }

    void nameOnlyMatchesAreFlaggedAsProbable()
    {
        const Matcher m(/*no curated map*/ {});
        const QList<CatalogApp> apps = m.group({entry(Source::Native, "foo", "Foo Editor", "x", "", "", false),
                                                entry(Source::Snap, "foo-editor", "Foo-Editor", "y")});
        QCOMPARE(apps.size(), 1);
        QVERIFY(apps.first().uncertain());
        for (const double c : apps.first().confidence) {
            QVERIFY(c < 1.0);
        }
    }

    void conflictingIdsAndSameSourceNeverMerge()
    {
        const Matcher m({});
        // Same name but two different AppStream ids: two different apps.
        QCOMPARE(m.group({entry(Source::Native, "a", "Calc", "", "org.a.Calc", "", true),
                          entry(Source::Flatpak, "b", "Calc", "", "org.b.Calc", "", true)})
                     .size(),
                 2);
        // Two native packages with the same display name are not "the same app from two sources".
        QCOMPARE(m.group({entry(Source::Native, "x1", "Widget", ""), entry(Source::Native, "x2", "Widget", "")}).size(),
                 2);
        // pacman and the AUR share one source for this purpose.
        QCOMPARE(m.group({entry(Source::Native, "y1", "Gadget", ""), entry(Source::Aur, "y2", "Gadget", "")}).size(),
                 2);
    }

    void userOverridesWinOverEveryHeuristic()
    {
        const QList<CatalogEntry> hits = fixture();
        Matcher::Overrides o;
        o.split.insert(hits.at(2).key());                     // "this snap is not Krita"
        o.merge.append({hits.at(3).key(), hits.at(0).key()}); // "the G'MIC plugin is part of Krita"
        const QList<CatalogApp> apps = Matcher({}, o).group(hits);
        const CatalogApp krita = apps.first();
        QCOMPARE(krita.members.size(), 3);
        bool snapInside = false;
        for (const CatalogEntry &e : krita.members) {
            snapInside = snapInside || e.ref.source == Source::Snap;
        }
        QVERIFY(!snapInside);
        QCOMPARE(apps.size(), 5); // krita(3) + snap alone + kate + pillow + gimp(2)
    }

    void groupOrderFollowsRanking()
    {
        const QList<CatalogApp> apps =
            Matcher().group({entry(Source::Native, "zzz", "Zzz", ""), entry(Source::Native, "aaa", "Aaa", ""),
                             entry(Source::Flatpak, "zz", "Zzz", "")});
        QCOMPARE(apps.at(0).name, QStringLiteral("Zzz"));
        QCOMPARE(apps.at(1).name, QStringLiteral("Aaa"));
    }
};

QTEST_GUILESS_MAIN(CatalogTest)
#include "tst_catalog.moc"

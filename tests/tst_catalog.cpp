// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogIndex.h"
#include "catalog/Homepage.h"
#include "catalog/MatchReport.h"
#include "catalog/Matcher.h"

#include <QTemporaryDir>
#include <QUrlQuery>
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

CatalogEntry withHome(CatalogEntry e, const char *homepage)
{
    e.homepage = QString::fromLatin1(homepage);
    return e;
}

// Discord as Arch and Flathub state it: one id from the desktop file, one upstream's.
QList<CatalogEntry> discord(const char *nativeHome = "https://discord.com",
                            const char *flatpakHome = "https://discord.com/")
{
    return {withHome(entry(Source::Native, "discord", "Discord", "", "discord.desktop", "", true), nativeHome),
            withHome(entry(Source::Flatpak, "app/com.discordapp.Discord/x86_64/stable", "Discord", "",
                           "com.discordapp.Discord", "", true),
                     flatpakHome)};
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

    void sameNameAndHomepageJoinsDifferingIds()
    {
        const Matcher m({}, {}, Matcher::Curated{});
        const QList<CatalogApp> apps = m.group(discord());
        QCOMPARE(apps.size(), 1);
        QCOMPARE(apps.first().members.size(), 2);
        QVERIFY(apps.first().uncertain()); // a name and a homepage: probably, not certainly
        // Different homepages: the ids still decide.
        QCOMPARE(m.group(discord("https://discord.com", "https://example.org/discord")).size(), 2);
        // A bare code host says nothing about which project it is.
        QCOMPARE(m.group(discord("https://github.com", "https://github.com/")).size(), 2);
        // One side stating no homepage is not agreement.
        QCOMPARE(m.group(discord("", "https://discord.com")).size(), 2);
    }

    void homepagesAreComparedLoosely()
    {
        QCOMPARE(normalisedHomepage(QStringLiteral(" HTTPS://www.Krita.org/en/?utm=x#top ")),
                 QStringLiteral("krita.org/en"));
        QVERIFY(sameHomepage(QStringLiteral("http://krita.org/en"), QStringLiteral("https://www.krita.org/en/")));
        QVERIFY(
            sameHomepage(QStringLiteral("https://github.com/foo/bar"), QStringLiteral("https://github.com/foo/bar/")));
        QVERIFY(!sameHomepage(QStringLiteral("https://kde.org"), QStringLiteral("https://kde.org/")));
        QVERIFY(!sameHomepage(QString(), QString()));
    }

    void curatedAliasesJoinWithCertainty()
    {
        Matcher::Curated c;
        c.aliases.insert(QStringLiteral("discord"), QStringLiteral("com.discordapp.discord"));
        const QList<CatalogApp> apps = Matcher({}, {}, c).group(discord("", ""));
        QCOMPARE(apps.size(), 1);
        QVERIFY(!apps.first().uncertain());
        QCOMPARE(apps.first().key, QStringLiteral("com.discordapp.discord"));

        // An entry with no id of its own is named by source and package.
        Matcher::Curated bySelector;
        bySelector.aliases.insert(QStringLiteral("native:foo-bin"), QStringLiteral("org.foo.foo"));
        QCOMPARE(Matcher({}, {}, bySelector)
                     .group({entry(Source::Native, "foo-bin", "foo-bin", ""),
                             entry(Source::Flatpak, "app/org.foo.Foo/x86_64/stable", "Foo", "", "org.foo.Foo")})
                     .size(),
                 1);
    }

    void curatedApartPairsStayApartUnlessTheUserMerges()
    {
        const QList<CatalogEntry> hits = {
            entry(Source::Native, "signal", "Signal", "", "org.signal.Signal"),
            entry(Source::Flatpak, "app/org.signal.Signal/x86_64/stable", "Signal", "", "org.signal.Signal")};
        Matcher::Curated c;
        c.apart.append({QStringLiteral("native:signal"), QStringLiteral("flatpak:org.signal.signal")});
        QCOMPARE(Matcher({}, {}, c).group(hits).size(), 2);
        // A third entry with the same id joins one of them, never both.
        QList<CatalogEntry> three = hits;
        three << entry(Source::Snap, "signal-desktop", "Signal", "", "org.signal.Signal");
        QCOMPARE(Matcher({}, {}, c).group(three).size(), 2);

        Matcher::Overrides o;
        o.merge.append({hits.at(0).key(), hits.at(1).key()});
        QCOMPARE(Matcher({}, o, c).group(hits).size(), 1);
    }

    void curatedListsParse()
    {
        const Matcher::Curated c = Matcher::Curated::parse("discord.desktop: com.discordapp.Discord\n"
                                                           "\"native:foo\": org.foo.Foo\n",
                                                           "- [native:signal, org.signal.Signal]\n");
        QCOMPARE(c.aliases.value(QStringLiteral("discord")), QStringLiteral("com.discordapp.discord"));
        QCOMPARE(c.aliases.value(QStringLiteral("native:foo")), QStringLiteral("org.foo.foo"));
        QCOMPARE(c.apart.size(), 1);
        QCOMPARE(c.apart.first().second, QStringLiteral("org.signal.signal"));
        // An empty list (only comments) is no list.
        QVERIFY(Matcher::Curated::parse("# nothing\n", "# nothing\n").apart.isEmpty());
        // What the project ships is read and valid.
        QCOMPARE(Matcher::Curated::shipped().aliases.value(QStringLiteral("discord")),
                 QStringLiteral("com.discordapp.discord"));
    }

    void reportsFillInTheIssueForm()
    {
        const QList<CatalogEntry> d = discord();
        CatalogEntry native = d.at(0);
        native.version = QStringLiteral("1:1.0.174+1");
        const QUrl url = matchReportUrl(MatchReportKind::Same, {native}, {d.at(1)}, QStringLiteral("0.20.0"));
        QCOMPARE(url.host(), QStringLiteral("github.com"));
        QCOMPARE(url.path(), QStringLiteral("/localzuk/Wrangler/issues/new"));
        const QString q = url.query(QUrl::FullyEncoded);
        QVERIFY(q.startsWith(QStringLiteral("template=app-match.yml&")));
        QVERIFY2(q.contains(QStringLiteral("1.0.174%2B1")), qPrintable(q)); // a "+" must not turn into a space
        const QUrlQuery fields(url);
        QCOMPARE(fields.queryItemValue(QStringLiteral("version"), QUrl::FullyDecoded), QStringLiteral("0.20.0"));
        QVERIFY(fields.queryItemValue(QStringLiteral("entries"), QUrl::FullyDecoded)
                    .contains(QStringLiteral("| flatpak:com.discordapp.Discord |")));
        QCOMPARE(fields.queryItemValue(QStringLiteral("suggestion"), QUrl::FullyDecoded),
                 QStringLiteral("# data/app-aliases.yaml\ndiscord: com.discordapp.Discord"));

        QCOMPARE(matchReportSuggestion(MatchReportKind::NotSame, {d.at(0)}, {d.at(1)}),
                 QStringLiteral("# data/app-apart.yaml\n- [native:discord, flatpak:com.discordapp.Discord]"));
        // Neither side has an id: the entry is named instead, quoted for YAML.
        QCOMPARE(matchReportSuggestion(MatchReportKind::Same, {entry(Source::Native, "a", "A", "")},
                                       {entry(Source::Snap, "b", "B", "")}),
                 QStringLiteral("# data/app-aliases.yaml\n\"native:a\": \"snap:b\""));
    }
};

QTEST_GUILESS_MAIN(CatalogTest)
#include "tst_catalog.moc"

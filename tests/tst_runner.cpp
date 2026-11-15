// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogIndex.h"
#include "catalog/RunnerSearch.h"

#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

namespace
{
CatalogEntry entry(Source s, const char *ref, const char *name, const char *summary, const char *asId = "")
{
    CatalogEntry e;
    e.ref = {s, QString::fromLatin1(ref)};
    e.name = QString::fromLatin1(name);
    e.summary = QString::fromLatin1(summary);
    e.appstreamId = QString::fromLatin1(asId);
    e.hasAppData = *asId;
    return e;
}
} // namespace

class RunnerTest : public QObject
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
        o.extra = {entry(Source::Native, "krita", "Krita", "Edit and paint images", "org.kde.krita"),
                   entry(Source::Flatpak, "app/org.kde.krita/x86_64/stable", "Krita", "Digital painting", "org.kde.krita"),
                   entry(Source::Snap, "krita", "Krita", "Digital painting"),
                   entry(Source::Aur, "krita-git", "krita-git", "Krita from git"),
                   entry(Source::Native, "kate", "Kate", "Text editor", "org.kde.kate")};
        QVERIFY(CatalogIndex::rebuild(path(), o));
    }
    void oneHitPerAppListingItsSources()
    {
        const auto hits = runnerSearch(path(), QStringLiteral("krita"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().title, QStringLiteral("Krita"));
        QVERIFY(hits.first().subtitle.contains(QStringLiteral("Flatpak")));
        // Snap and AUR are never offered from the runner: they need the network or an opt-in.
        QVERIFY(!hits.first().subtitle.contains(QStringLiteral("Snap")));
        QVERIFY(!hits.first().subtitle.contains(QStringLiteral("AUR")));
        int krita = 0;
        for (const auto &h : hits) {
            krita += h.title == QStringLiteral("Krita");
        }
        QCOMPARE(krita, 1);
    }
    void shortQueriesAndMissingIndexGiveNothing()
    {
        QVERIFY(runnerSearch(path(), QStringLiteral("kr")).isEmpty());
        QVERIFY(runnerSearch(path(), QString()).isEmpty());
        QVERIFY(runnerSearch(dir.filePath(QStringLiteral("nope.sqlite")), QStringLiteral("krita")).isEmpty());
    }
    void respectsTheLimitAndRanksExactFirst()
    {
        QVERIFY(runnerSearch(path(), QStringLiteral("kde"), 1).size() <= 1);
        const auto hits = runnerSearch(path(), QStringLiteral("kate"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().title, QStringLiteral("Kate"));
        QVERIFY(hits.first().relevance >= 0.9);
    }
    void pageArgumentIsSafeForTheStartupParser()
    {
        RunnerHit h;
        h.title = QStringLiteral("Foo: Bar");
        QCOMPARE(runnerPageArgument(h), QStringLiteral("choose:Foo Bar"));
    }
};

QTEST_GUILESS_MAIN(RunnerTest)
#include "tst_runner.moc"

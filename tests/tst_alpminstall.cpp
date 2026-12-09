// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler::Alpm;

// Installing and planning against a real pacman repository (file://) served from disk. libalpm does the resolving,
// downloading and committing exactly as it does on the live system; only the root and the repository differ.
class AlpmInstallTest : public QObject
{
    Q_OBJECT

    static QSet<QString> set(const QStringList &l) { return QSet<QString>(l.begin(), l.end()); }

  private Q_SLOTS:
    // A file put there by hand, which no package owns.
    static void strayFile(ScratchRoot &s, const QString &rel, const QByteArray &content = "mine\n")
    {
        QDir().mkpath(QFileInfo(s.file(rel)).absolutePath());
        QFile f(s.file(rel));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(content);
    }

    void aFileInTheWayIsNamed()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        strayFile(s, QStringLiteral("usr/bin/app"));
        const Plan p = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        QVERIFY2(p.ok, qPrintable(p.error)); // pacman only looks at files once the packages are downloaded
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, p.names());
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QStringLiteral("app: /")) &&
                     r.error.contains(QStringLiteral("usr/bin/app exists in filesystem")),
                 qPrintable(r.error));
        QVERIFY(r.installedTargets.isEmpty());
    }

    void filesInTheWayAreFoundBeforehandFromTheFileLists()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}, {QStringLiteral("other")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        QVERIFY(s.install({{QStringLiteral("owner")}}));
        strayFile(s, QStringLiteral("usr/bin/app"));
        QVERIFY(!filesInTheWay(s.ctx, {QStringLiteral("app")}).checked); // no file lists yet (pacman -Fy)
        QVERIFY(QFile::copy(s.dir.path() + QStringLiteral("/repo-testrepo/testrepo.files.tar.gz"),
                            s.ctx.dbPath + QStringLiteral("/sync/testrepo.files")));
        const FilesCheck c = filesInTheWay(s.ctx, {QStringLiteral("app"), QStringLiteral("other")});
        QVERIFY(c.checked);
        QCOMPARE(c.files.size(), 1);
        QCOMPARE(c.files.first().package, QStringLiteral("app"));
        QCOMPARE(c.files.first().path, QStringLiteral("/usr/bin/app"));
        QCOMPARE(c.files.first().size, 5);
    }

    void aFileTheUserAgreedToMoveIsSetAsideAndTheInstallGoesIn()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        strayFile(s, QStringLiteral("usr/bin/app"), "mine\n");
        const Plan p = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        InstallOptions o;
        o.setAside = {QStringLiteral("/usr/bin/app")};
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, p.names(), o);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(s.installed(QStringLiteral("app")));
        QCOMPARE(r.setAside.size(), 1);
        const QString moved = r.setAside.first().section(QStringLiteral(" -> "), 1);
        QVERIFY2(moved.startsWith(setAsideFolder(s.ctx) + QLatin1Char('/')), qPrintable(moved));
        QVERIFY(moved.endsWith(QStringLiteral("/usr/bin/app")));
        QFile kept(moved);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("mine\n")); // the user's file is kept, not lost
        QFile now(s.file(QStringLiteral("usr/bin/app")));
        QVERIFY(now.open(QIODevice::ReadOnly));
        QCOMPARE(now.readAll(), QByteArray("#!/bin/sh\n")); // and the package's is in its place
    }

    void onlyFilesTheUserAgreedToAndNoPackageOwnsAreEverMoved()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}, {QStringLiteral("other")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        strayFile(s, QStringLiteral("usr/bin/app"));
        strayFile(s, QStringLiteral("usr/bin/other"));
        const QStringList targets{QStringLiteral("app"), QStringLiteral("other")};
        const Plan p = planInstall(s.ctx, targets, SystemUpgrade::Yes);
        InstallOptions o;
        o.setAside = {QStringLiteral("/usr/bin/app")}; // but not /usr/bin/other
        const Result r = installPackages(s.ctx, targets, p.names(), o);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QStringLiteral("did not agree to move /usr/bin/other")), qPrintable(r.error));
        QVERIFY(QFile::exists(s.file(QStringLiteral("usr/bin/app")))); // all or nothing: neither was moved
        QVERIFY(!QFileInfo::exists(setAsideFolder(s.ctx)));
        QVERIFY(!s.installed(QStringLiteral("app")));

        // A file another package owns is never moved, even when asked: that is a clash between packages.
        ScratchRoot t;
        QVERIFY(t.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(t.ctx).ok);
        ScratchRoot::Pkg owner;
        owner.name = QStringLiteral("owner");
        owner.extraFiles = {QStringLiteral("usr/bin/app")};
        QVERIFY(t.install({owner}));
        const Plan q = planInstall(t.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        o.setAside = {QStringLiteral("/usr/bin/app")};
        const Result owned = installPackages(t.ctx, {QStringLiteral("app")}, q.names(), o);
        QVERIFY(!owned.ok);
        QVERIFY2(owned.error.contains(QStringLiteral("owner")), qPrintable(owned.error));
        QVERIFY(QFile::exists(t.file(QStringLiteral("usr/bin/app"))));
        QVERIFY(!QFileInfo::exists(setAsideFolder(t.ctx)));

        // A path that is not a plain absolute path is refused before anything starts.
        o.setAside = {QStringLiteral("/etc/../etc/passwd")};
        QVERIFY(!installPackages(s.ctx, targets, p.names(), o).ok);
    }

    void oneThatCannotGoInDoesNotHoldBackTheOthers()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}, {QStringLiteral("other")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        strayFile(s, QStringLiteral("usr/bin/app"));
        const QStringList targets{QStringLiteral("app"), QStringLiteral("other")};
        const Plan p = planInstall(s.ctx, targets, SystemUpgrade::Yes);
        QVERIFY(!installPackages(s.ctx, targets, p.names()).ok); // together, the stray file stops both
        QVERIFY(!s.installed(QStringLiteral("other")));
        InstallOptions o;
        o.oneByOne = true;
        const Result r = installPackages(s.ctx, targets, p.names(), o);
        QVERIFY(!r.ok);
        QCOMPARE(r.installedTargets, QStringList{QStringLiteral("other")});
        QVERIFY(s.installed(QStringLiteral("other")));
        QVERIFY(!s.installed(QStringLiteral("app")));
        QVERIFY2(r.error.startsWith(QStringLiteral("1 of 2 could not be installed")), qPrintable(r.error));
    }

    void refreshDownloadsTheSyncDatabases()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(!QFile::exists(s.ctx.dbPath + QStringLiteral("/sync/testrepo.db")));
        const Result r = refreshDatabases(s.ctx);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(QFile::exists(s.ctx.dbPath + QStringLiteral("/sync/testrepo.db")));
    }

    void aPrivateRefreshSeesNewUpdatesWithoutTouchingTheSystemLists()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app"), QStringLiteral("1.0-1")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        QVERIFY(s.install({{QStringLiteral("app"), QStringLiteral("1.0-1")}}));
        // The repository moves on, but the system's lists have not been refreshed (nobody ran pacman -Sy).
        QTest::qSleep(1200); // libalpm compares database dates to the second
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app"), QStringLiteral("2.0-1")}}));
        const QByteArray before = [&] {
            QFile f(s.ctx.dbPath + QStringLiteral("/sync/testrepo.db"));
            f.open(QIODevice::ReadOnly);
            return f.readAll();
        }();
        QCOMPARE(planUpgrade(s.ctx).upgrade.size(), 0); // what the old behaviour showed: nothing

        const QString priv = s.dir.path() + QStringLiteral("/private-db");
        const Result r = refreshPrivateCopy(s.ctx, priv);
        QVERIFY2(r.ok, qPrintable(r.error));
        const Plan p = planUpgradeIn(s.ctx, priv);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(p.upgrade.size(), 1);
        QCOMPARE(p.upgrade.first().name, QStringLiteral("app"));
        QCOMPARE(p.upgrade.first().version, QStringLiteral("2.0-1"));
        QCOMPARE(p.upgrade.first().oldVersion, QStringLiteral("1.0-1"));

        // The system's own lists and installed packages are exactly as they were.
        QFile f(s.ctx.dbPath + QStringLiteral("/sync/testrepo.db"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), before);
        QCOMPARE(s.version(QStringLiteral("app")), QStringLiteral("1.0-1"));
        QVERIFY(QFileInfo(priv + QStringLiteral("/local")).isSymLink());
        QVERIFY(!lockHeld(s.ctx));
        // Done twice, it still works (the copy is reused).
        QVERIFY(refreshPrivateCopy(s.ctx, priv).ok);
    }

    void planListsTheTargetAndWhatItPullsIn()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(
            QStringLiteral("testrepo"),
            {{QStringLiteral("app"), QStringLiteral("1.0-1"), {QStringLiteral("libfoo"), QStringLiteral("libbar>=2")}},
             {QStringLiteral("libfoo")},
             {QStringLiteral("libbar"), QStringLiteral("2.1-1")},
             {QStringLiteral("unrelated")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Plan p = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::No);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(set(p.names()),
                 (QSet<QString>{QStringLiteral("app"), QStringLiteral("libfoo"), QStringLiteral("libbar")}));
        QVERIFY(p.upgrade.isEmpty());
        QCOMPARE(p.install.size(), 3);
        QVERIFY(!p.systemUpgrade);
        QVERIFY(p.downloadBytes > 0);
        // Four KiB each as declared in the test packages' .PKGINFO.
        QCOMPARE(p.installDeltaBytes, qint64(3 * 4096));
        QCOMPARE(p.install.first().repo, QStringLiteral("testrepo"));
        // Planning is read-only: nothing was installed.
        QVERIFY(!s.installed(QStringLiteral("app")));
        QVERIFY(!lockHeld(s.ctx));
    }

    void planReportsProblemsPlainly()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(
            QStringLiteral("testrepo"),
            {{QStringLiteral("broken"), QStringLiteral("1.0-1"), {QStringLiteral("does-not-exist")}},
             {QStringLiteral("newcomer"), QStringLiteral("1.0-1"), {}, {}, true, {QStringLiteral("incumbent")}},
             {QStringLiteral("incumbent")},
             {QStringLiteral("already")}}));
        QVERIFY(s.install({{QStringLiteral("incumbent")}, {QStringLiteral("already")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        Plan p = planInstall(s.ctx, {QStringLiteral("nope")}, SystemUpgrade::No);
        QVERIFY(!p.ok);
        QVERIFY2(p.error.contains(QStringLiteral("not found")), qPrintable(p.error));
        p = planInstall(s.ctx, {QStringLiteral("broken")}, SystemUpgrade::No);
        QVERIFY(!p.ok);
        QVERIFY2(p.error.contains(QStringLiteral("does-not-exist")), qPrintable(p.error));
        p = planInstall(s.ctx, {QStringLiteral("newcomer")}, SystemUpgrade::No); // conflicts with an installed package
        QVERIFY(!p.ok);
        QVERIFY2(p.error.contains(QStringLiteral("conflict")), qPrintable(p.error));
        p = planInstall(s.ctx, {QStringLiteral("already")}, SystemUpgrade::No);
        QVERIFY(!p.ok);
        QVERIFY(p.error.contains(QStringLiteral("already installed")));
        QVERIFY(!planInstall(s.ctx, {QStringLiteral("../x")}, SystemUpgrade::No).ok);
        QVERIFY(!planInstall(s.ctx, {}, SystemUpgrade::No).ok);
    }

    void aPartialUpgradeIsNeverPlanned()
    {
        ScratchRoot s;
        // The system has old-1.0; the repository, refreshed since, has old-2.0 and a new app that does not need it.
        QVERIFY(s.install({{QStringLiteral("old"), QStringLiteral("1.0-1")}}));
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"),
                           {{QStringLiteral("old"), QStringLiteral("2.0-1")}, {QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);

        // What pacman -S app would print: just the target.
        const Plan bare = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::No);
        QVERIFY(bare.ok);
        QCOMPARE(bare.names(), QStringList{QStringLiteral("app")});

        // What Wrangler does: update the system and install, as one plan.
        const Plan combined = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        QVERIFY2(combined.ok, qPrintable(combined.error));
        QVERIFY(combined.systemUpgrade);
        QCOMPARE(combined.upgrade.size(), 1);
        QCOMPARE(combined.upgrade.first().name, QStringLiteral("old"));
        QCOMPARE(combined.upgrade.first().oldVersion, QStringLiteral("1.0-1"));
        QCOMPARE(combined.upgrade.first().version, QStringLiteral("2.0-1"));
        QCOMPARE(set(combined.names()), (QSet<QString>{QStringLiteral("app"), QStringLiteral("old")}));

        // The install itself always upgrades too.
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, combined.names());
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(s.installed(QStringLiteral("app")));
        QCOMPARE(s.version(QStringLiteral("old")), QStringLiteral("2.0-1"));
    }

    void installDoesExactlyWhatThePreviewSaid()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"),
                           {{QStringLiteral("app"), QStringLiteral("1.0-1"), {QStringLiteral("libfoo")}},
                            {QStringLiteral("libfoo")},
                            {QStringLiteral("other")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Plan p = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        QVERIFY(p.ok);
        QStringList lines;
        int progress = -1;
        s.ctx.log = [&](const QString &l) { lines << l; };
        s.ctx.progress = [&](int v) { progress = v; };
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, p.names());
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(set(r.affected), set(p.names()));
        QVERIFY(s.installed(QStringLiteral("app")) && s.installed(QStringLiteral("libfoo")));
        QVERIFY(!s.installed(QStringLiteral("other")));
        QVERIFY(QFile::exists(s.file(QStringLiteral("usr/bin/app"))));
        QVERIFY(!lines.filter(QStringLiteral("installing")).isEmpty());
        // The dependency came in as a dependency, the target as chosen.
        QCOMPARE(s.reason(QStringLiteral("app")), 0);
        QCOMPARE(s.reason(QStringLiteral("libfoo")), 1);
    }

    void aTransactionReportsWhatItIsDoingAndHowFarItHasGot()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"),
                           {{QStringLiteral("app"), QStringLiteral("1.0-1"), {QStringLiteral("libfoo")}},
                            {QStringLiteral("libfoo")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Plan p = planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::Yes);
        QVERIFY(p.ok);
        QList<QVariantMap> statuses;
        s.ctx.status = [&](const QVariantMap &m) { statuses << m; };
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, p.names());
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!statuses.isEmpty());

        bool installing = false;
        for (const QVariantMap &m : statuses) {
            const double total = m.value(QStringLiteral("total")).toDouble();
            if (total > 0) {
                QVERIFY(m.value(QStringLiteral("done")).toDouble() <= total); // never past the whole
                QVERIFY(m.value(QStringLiteral("done")).toDouble() >= 0);
            }
            const int pct = m.value(QStringLiteral("percent")).toInt();
            QVERIFY(pct >= -1 && pct <= 100);
            if (m.value(QStringLiteral("phase")).toString() == QLatin1String("install")) {
                installing = true;
                QVERIFY(m.value(QStringLiteral("steps")).toInt() >= 1); // "installing 1 of 2"
                QVERIFY(m.value(QStringLiteral("step")).toInt() <= m.value(QStringLiteral("steps")).toInt());
                QVERIFY(m.value(QStringLiteral("text")).toString().startsWith(QStringLiteral("Installing")));
            }
        }
        QVERIFY(installing);
    }

    void aChangedPlanStopsBeforeAnythingIsInstalled()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"),
                           {{QStringLiteral("app"), QStringLiteral("1.0-1"), {QStringLiteral("libfoo")}},
                            {QStringLiteral("libfoo")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        // The user saw only "app"; the real plan also needs libfoo (say a mirror changed in between).
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, {QStringLiteral("app")});
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QStringLiteral("plan changed")) && r.error.contains(QStringLiteral("libfoo")),
                 qPrintable(r.error));
        QVERIFY(!s.installed(QStringLiteral("app")) && !s.installed(QStringLiteral("libfoo")));
        QVERIFY(!QFile::exists(s.file(QStringLiteral("usr/bin/app"))));
    }

    void providerChoicesAreMadeAndReported()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"),
                           {{QStringLiteral("needs-editor"), QStringLiteral("1.0-1"), {QStringLiteral("editor")}},
                            {QStringLiteral("alpha"), QStringLiteral("1.0-1"), {}, {QStringLiteral("editor")}},
                            {QStringLiteral("beta"), QStringLiteral("1.0-1"), {}, {QStringLiteral("editor")}}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Plan p = planInstall(s.ctx, {QStringLiteral("needs-editor")}, SystemUpgrade::No);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(p.names().size(), 2);
        QVERIFY2(!p.warnings.isEmpty() && p.warnings.first().contains(QStringLiteral("editor")),
                 "the automatic provider choice must be reported");
    }

    void noConfirmedListMeansNoInstall()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, {});
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("confirmed")));
        QVERIFY(!s.installed(QStringLiteral("app")));
    }

    void busyDatabaseIsWaitedForNotBroken()
    {
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        QFile lock(lockFilePath(s.ctx));
        QVERIFY(lock.open(QIODevice::WriteOnly));
        lock.close();
        Result r = installPackages(s.ctx, {QStringLiteral("app")}, {QStringLiteral("app")});
        QVERIFY(!r.ok && r.busy);
        r = refreshDatabases(s.ctx);
        QVERIFY(!r.ok && r.busy);
        // Planning does not need the lock.
        QVERIFY(planInstall(s.ctx, {QStringLiteral("app")}, SystemUpgrade::No).ok);
        QVERIFY(!s.installed(QStringLiteral("app")));
    }

    // Phase 5 acceptance: the preview is what `pacman -S --print` says, on this machine's real repositories.
    // Read-only: planning takes no lock and installs nothing.
    void previewMatchesPacmanSPrintOnTheLiveSystem()
    {
        Context live;
        if (!QFile::exists(QStringLiteral("/var/lib/pacman/sync")) || !loadFromPacmanConf(live)) {
            QSKIP("no pacman repositories here");
        }
        // Candidates: packages in the sync databases that are not installed, spread across the alphabet.
        QStringList candidates;
        {
            alpm_errno_t err;
            alpm_handle_t *h = alpm_initialize("/", "/var/lib/pacman", &err);
            QVERIFY(h);
            for (const RepoSpec &r : live.repos) {
                alpm_register_syncdb(h, r.name.toUtf8().constData(), ALPM_SIG_USE_DEFAULT);
            }
            QSet<QString> seen;
            for (alpm_list_t *d = alpm_get_syncdbs(h); d; d = d->next) {
                for (alpm_list_t *i = alpm_db_get_pkgcache(static_cast<alpm_db_t *>(d->data)); i; i = i->next) {
                    const QString n = QString::fromUtf8(alpm_pkg_get_name(static_cast<alpm_pkg_t *>(i->data)));
                    if (!seen.contains(n) && !alpm_db_get_pkg(alpm_get_localdb(h), n.toUtf8().constData())) {
                        seen.insert(n);
                        candidates << n;
                    }
                }
            }
            alpm_release(h);
        }
        candidates.sort();
        QVERIFY(candidates.size() > 100);

        int compared = 0, refused = 0;
        const int step = int(candidates.size()) / 24;
        for (int k = 0; k < candidates.size() && compared < 24; k += qMax(1, step)) {
            const QString name = candidates.at(k);
            QProcess p;
            p.setProgram(QStringLiteral("pacman"));
            p.setArguments({QStringLiteral("-Sp"), QStringLiteral("--noconfirm"), QStringLiteral("--print-format"),
                            QStringLiteral("%n"), name});
            p.start();
            p.closeWriteChannel();
            QVERIFY(p.waitForFinished(60000));
            const Plan plan = planInstall(live, {name}, SystemUpgrade::No);
            ++compared;
            if (p.exitCode() != 0) {
                QVERIFY2(!plan.ok, qPrintable(name + QStringLiteral(": pacman refuses but we plan it")));
                ++refused;
                continue;
            }
            QSet<QString> expected;
            for (const QByteArray &l : p.readAllStandardOutput().split('\n')) {
                if (!l.trimmed().isEmpty()) {
                    expected.insert(QString::fromUtf8(l.trimmed()));
                }
            }
            if (!plan.ok && plan.error.contains(QStringLiteral("conflict"))) {
                // pacman -Sp --noconfirm quietly answers "remove the conflicting package"; Wrangler never removes an
                // installed package to make room unasked, so it refuses and says which one is in the way.
                ++refused;
                continue;
            }
            QVERIFY2(plan.ok, qPrintable(name + QStringLiteral(": ") + plan.error));
            QVERIFY2(set(plan.names()) == expected,
                     qPrintable(name + QStringLiteral(": ours=") + plan.names().join(QLatin1Char(',')) +
                                QStringLiteral(" pacman=") + QStringList(expected.values()).join(QLatin1Char(','))));
        }
        qInfo("install preview agreed with pacman -Sp on %d packages (%d of them refused by both)", compared, refused);
        QVERIFY(compared >= 20);
    }

    // Phase 6 acceptance: the update list is what `pacman -Su --print` says on this machine (read-only).
    void upgradePlanMatchesPacmanSuPrintOnTheLiveSystem()
    {
        Context live;
        if (!QFile::exists(QStringLiteral("/var/lib/pacman/sync")) || !loadFromPacmanConf(live)) {
            QSKIP("no pacman repositories here");
        }
        QProcess p;
        p.setProgram(QStringLiteral("pacman"));
        p.setArguments({QStringLiteral("-Sup"), QStringLiteral("--noconfirm"), QStringLiteral("--print-format"),
                        QStringLiteral("%n")});
        p.start();
        p.closeWriteChannel();
        QVERIFY(p.waitForFinished(60000));
        QVERIFY2(p.exitCode() == 0, "pacman -Sup failed here");
        QSet<QString> expected;
        for (const QByteArray &l : p.readAllStandardOutput().split('\n')) {
            if (!l.trimmed().isEmpty()) {
                expected.insert(QString::fromUtf8(l.trimmed()));
            }
        }
        const Plan plan = planUpgrade(live);
        QVERIFY2(plan.ok, qPrintable(plan.error));
        QVERIFY2(set(plan.names()) == expected,
                 qPrintable(QStringLiteral("ours=%1 pacman=%2").arg(plan.names().size()).arg(expected.size())));
        qInfo("update list agrees with pacman -Su: %d packages, %lld bytes to download, %d held back",
              int(expected.size()), plan.downloadBytes, int(plan.heldBack.size()));
    }

    void upgradePlanListsExactlyWhatIsOutOfDate()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("alpha"), QStringLiteral("1.0-1")},
                           {QStringLiteral("beta"), QStringLiteral("1.0-1")},
                           {QStringLiteral("current"), QStringLiteral("3.0-1")}}));
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("alpha"), QStringLiteral("1.1-1")},
                                                        {QStringLiteral("beta"), QStringLiteral("2.0-1")},
                                                        {QStringLiteral("current"), QStringLiteral("3.0-1")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Plan p = planUpgrade(s.ctx);
        QVERIFY2(p.ok, qPrintable(p.error));
        QVERIFY(p.systemUpgrade);
        QVERIFY(p.install.isEmpty());
        QCOMPARE(set(p.names()), (QSet<QString>{QStringLiteral("alpha"), QStringLiteral("beta")}));
        for (const PackageChange &c : p.upgrade) {
            QCOMPARE(c.oldVersion, QStringLiteral("1.0-1"));
        }
        QVERIFY(!p.rebootAdvised);
        QVERIFY(!s.version(QStringLiteral("alpha")).startsWith(QStringLiteral("1.1"))); // planning changed nothing

        // Nothing confirmed, nothing done.
        QVERIFY(!upgradeSystem(s.ctx, {}).ok);
        // A list that no longer matches reality stops the upgrade.
        const Result stale = upgradeSystem(s.ctx, {QStringLiteral("alpha")});
        QVERIFY(!stale.ok);
        QVERIFY2(stale.error.contains(QStringLiteral("plan changed")) && stale.error.contains(QStringLiteral("beta")),
                 qPrintable(stale.error));
        QCOMPARE(s.version(QStringLiteral("beta")), QStringLiteral("1.0-1"));

        const Result r = upgradeSystem(s.ctx, p.names());
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(s.version(QStringLiteral("alpha")), QStringLiteral("1.1-1"));
        QCOMPARE(s.version(QStringLiteral("beta")), QStringLiteral("2.0-1"));
        QVERIFY(planUpgrade(s.ctx).names().isEmpty()); // in sync again
    }

    // A package merged back into another: the new one replaces and conflicts with the old ones only up to a version
    // bound, and the distribution's own rebuild of the old ones is newer than that bound. pacman then leaves them
    // installed and stops on the files they share (seen with geocode-glib, geocode-glib-2 and geocode-glib-common).
    static void mergedPackage(ScratchRoot &s)
    {
        ScratchRoot::Pkg geo2{QStringLiteral("geo2"), QStringLiteral("1.0-5.4")};
        geo2.explicitReason = false;
        geo2.depends = {QStringLiteral("geocommon")};
        geo2.extraFiles = {QStringLiteral("usr/lib/libgeo.so")};
        ScratchRoot::Pkg common{QStringLiteral("geocommon"), QStringLiteral("1.0-5.4")};
        common.explicitReason = false;
        common.extraFiles = {QStringLiteral("usr/share/geo/poi.svg")};
        ScratchRoot::Pkg maps{QStringLiteral("maps")};
        maps.depends = {QStringLiteral("geo2")};
        QVERIFY(s.install({geo2, common, maps, {QStringLiteral("cal"), QStringLiteral("1.0-1")}}));

        ScratchRoot::Pkg geo{QStringLiteral("geo"), QStringLiteral("1.0-6")};
        geo.provides = {QStringLiteral("geo2=1.0-6")};
        geo.conflicts = {QStringLiteral("geo2<=1.0-5"), QStringLiteral("geocommon<=1.0-5")};
        geo.replaces = {QStringLiteral("geo2<=1.0-5")};
        geo.extraFiles = {QStringLiteral("usr/lib/libgeo.so"), QStringLiteral("usr/share/geo/poi.svg")};
        ScratchRoot::Pkg cal{QStringLiteral("cal"), QStringLiteral("1.0-2")};
        cal.depends = {QStringLiteral("geo")};
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {geo, cal, maps}));
        QVERIFY(refreshDatabases(s.ctx).ok);
    }

    void installedPackagesANewOneTakesOverFromAreOfferedForRemoval()
    {
        ScratchRoot s;
        mergedPackage(s);
        if (QTest::currentTestFailed()) {
            return;
        }
        const Plan p = planUpgrade(s.ctx);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(set(p.names()), (QSet<QString>{QStringLiteral("cal"), QStringLiteral("geo")}));
        QVERIFY(p.remove.isEmpty());
        QCOMPARE(p.takeovers.size(), 2);
        QCOMPARE(p.takeovers.at(0).package, QStringLiteral("geo2"));
        QCOMPARE(p.takeovers.at(0).by, QStringLiteral("geo"));
        QCOMPARE(p.takeovers.at(1).package, QStringLiteral("geocommon")); // only geo2 needed it
        QCOMPARE(p.takeovers.at(1).by, QStringLiteral("geo"));

        // Without agreeing, pacman stops on the shared files, as it does on the command line.
        const Result refused = upgradeSystem(s.ctx, p.names());
        QVERIFY(!refused.ok);
        QVERIFY2(refused.error.contains(QStringLiteral("exists in filesystem (owned by geo2)")),
                 qPrintable(refused.error));
        QVERIFY(s.installed(QStringLiteral("geo2")));
        QCOMPARE(s.version(QStringLiteral("cal")), QStringLiteral("1.0-1"));

        // Only what a new package takes over from may be removed this way, and never more than was agreed.
        const Result unrelated = upgradeSystem(s.ctx, p.names(), {QStringLiteral("maps")});
        QVERIFY(!unrelated.ok);
        QVERIFY2(unrelated.error.contains(QStringLiteral("takes over from maps")), qPrintable(unrelated.error));
        QVERIFY(s.installed(QStringLiteral("maps")));
        const Result partly = upgradeSystem(s.ctx, p.names(), {QStringLiteral("geo2")});
        QVERIFY(!partly.ok);
        QVERIFY(s.installed(QStringLiteral("geo2")));
        QVERIFY(!upgradeSystem(s.ctx, p.names(), {QStringLiteral("-geo2")}).ok);

        const Result r = upgradeSystem(s.ctx, p.names(), {QStringLiteral("geo2"), QStringLiteral("geocommon")});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!s.installed(QStringLiteral("geo2")));
        QVERIFY(!s.installed(QStringLiteral("geocommon")));
        QCOMPARE(s.version(QStringLiteral("geo")), QStringLiteral("1.0-6"));
        QCOMPARE(s.version(QStringLiteral("cal")), QStringLiteral("1.0-2"));
        QVERIFY(s.installed(QStringLiteral("maps"))); // its need for geo2 is met by geo now
        QVERIFY(QFileInfo::exists(s.file(QStringLiteral("usr/lib/libgeo.so"))));
        const Plan after = planUpgrade(s.ctx);
        QVERIFY(after.names().isEmpty());
        QVERIFY(after.takeovers.isEmpty());
    }

    void packagesThatOnlyShareANameAreNotOfferedForRemoval()
    {
        ScratchRoot s;
        ScratchRoot::Pkg pulse{QStringLiteral("pulse")};
        pulse.explicitReason = false;
        ScratchRoot::Pkg player{QStringLiteral("player")};
        player.depends = {QStringLiteral("pulse")};
        ScratchRoot::Pkg pipe{QStringLiteral("pipe"), QStringLiteral("1.0-1")};
        pipe.provides = {QStringLiteral("pulse")};
        QVERIFY(s.install({pulse,
                           player,
                           pipe,
                           {QStringLiteral("qtold"), QStringLiteral("3.0-1")},
                           {QStringLiteral("editor")},
                           {QStringLiteral("suite"), QStringLiteral("1.0-1")}}));

        ScratchRoot::Pkg pipeNew = pipe;
        pipeNew.version = QStringLiteral("1.1-1"); // already provided it: the two have lived side by side
        ScratchRoot::Pkg newer{QStringLiteral("newpkg")};
        newer.conflicts = {QStringLiteral("qtold<2")}; // a version bound that the installed one is outside of
        ScratchRoot::Pkg editorNg{QStringLiteral("editor-ng")};
        editorNg.provides = {QStringLiteral("editor")}; // a package the user chose is not removed for a name
        ScratchRoot::Pkg suite{QStringLiteral("suite"), QStringLiteral("1.1-1")};
        suite.depends = {QStringLiteral("newpkg"), QStringLiteral("editor-ng")};
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {pipeNew, newer, editorNg, suite}));
        QVERIFY(refreshDatabases(s.ctx).ok);

        const Plan p = planUpgrade(s.ctx);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(set(p.names()), (QSet<QString>{QStringLiteral("pipe"), QStringLiteral("newpkg"),
                                                QStringLiteral("editor-ng"), QStringLiteral("suite")}));
        QVERIFY(p.takeovers.isEmpty());
    }

    void ignoredPackagesAreReportedAsHeldBack()
    {
        ScratchRoot s;
        QVERIFY(s.install(
            {{QStringLiteral("pinned"), QStringLiteral("1.0-1")}, {QStringLiteral("linux"), QStringLiteral("6.1-1")}}));
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("pinned"), QStringLiteral("2.0-1")},
                                                        {QStringLiteral("linux"), QStringLiteral("6.2-1")}}));
        QVERIFY(refreshDatabases(s.ctx).ok);
        s.ctx.ignorePkgs = {QStringLiteral("pinned")};
        const Plan p = planUpgrade(s.ctx);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(p.heldBack, QStringList{QStringLiteral("pinned")});
        QCOMPARE(p.names(), QStringList{QStringLiteral("linux")});
        QVERIFY(p.rebootAdvised); // a kernel is part of it
    }

    void readsServersKeysAndSignatureLevelsFromPacmanConf()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("pacman-conf")).isEmpty()) {
            QSKIP("pacman-conf is not installed");
        }
        QTemporaryDir dir;
        const QString mirrors = dir.filePath(QStringLiteral("mirrorlist"));
        QFile ml(mirrors);
        QVERIFY(ml.open(QIODevice::WriteOnly));
        ml.write("Server = https://mirror.example/$repo/os/$arch\nServer = https://two.example/$repo/os/$arch\n");
        ml.close();
        const QString gpg = dir.filePath(QStringLiteral("gnupg"));
        QVERIFY(QDir().mkpath(gpg)); // pacman-conf insists that GPGDir exists
        Context ctx;
        ctx.confFile = dir.filePath(QStringLiteral("pacman.conf"));
        QFile conf(ctx.confFile);
        QVERIFY(conf.open(QIODevice::WriteOnly));
        conf.write("[options]\nArchitecture = x86_64\nGPGDir = " + gpg.toUtf8() +
                   "\nSigLevel = Required DatabaseOptional\n"
                   "IgnorePkg = held\n\n[core]\nInclude = " +
                   mirrors.toUtf8() + "\n\n[local]\nSigLevel = Never\nServer = file:///srv/local\n");
        conf.close();
        QVERIFY(loadFromPacmanConf(ctx));
        QCOMPARE(ctx.repos.size(), 2);
        QCOMPARE(ctx.repos.at(0).name, QStringLiteral("core"));
        QCOMPARE(ctx.repos.at(0).servers, (QStringList{QStringLiteral("https://mirror.example/core/os/x86_64"),
                                                       QStringLiteral("https://two.example/core/os/x86_64")}));
        QCOMPARE(ctx.repos.at(1).servers, QStringList{QStringLiteral("file:///srv/local")});
        QCOMPARE(ctx.repos.at(1).sigLevel & (ALPM_SIG_PACKAGE | ALPM_SIG_DATABASE), 0); // Never
        QVERIFY(ctx.repos.at(0).sigLevel & ALPM_SIG_PACKAGE);                           // Required
        QCOMPARE(QDir(ctx.gpgDir).canonicalPath(), QDir(gpg).canonicalPath());
        QCOMPARE(ctx.architectures, QStringList{QStringLiteral("x86_64")});
        QCOMPARE(ctx.ignorePkgs, QStringList{QStringLiteral("held")});
    }

    void signatureLevelsParseLikePacmanConf()
    {
        // A scratch repo marked SigLevel=Required with no signatures must be refused, not silently trusted.
        ScratchRoot s;
        QVERIFY(s.makeRepo(QStringLiteral("testrepo"), {{QStringLiteral("app")}}));
        s.ctx.repos[0].sigLevel = ALPM_SIG_PACKAGE; // package signatures required
        s.ctx.remoteFileSigLevel = ALPM_SIG_PACKAGE;
        s.ctx.localFileSigLevel = ALPM_SIG_PACKAGE;
        QVERIFY(refreshDatabases(s.ctx).ok);
        const Result r = installPackages(s.ctx, {QStringLiteral("app")}, {QStringLiteral("app")});
        QVERIFY2(!r.ok, "an unsigned package must not install when signatures are required");
        QVERIFY(!s.installed(QStringLiteral("app")));
    }
};

QTEST_GUILESS_MAIN(AlpmInstallTest)
#include "tst_alpminstall.moc"

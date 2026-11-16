// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AlpmScratch.h"

#include <QFileInfo>
#include <QStandardPaths>
#include <QtTest>

using namespace Wrangler::Alpm;

// Real libalpm transactions against a scratch root. These stand in for the "throwaway CachyOS root"
// container: same code path, no network, no root, and nothing on the live system is involved.
class AlpmOpsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void packageNamesAreValidated()
    {
        QVERIFY(validPackageName(QStringLiteral("lib32-mesa")));
        QVERIFY(validPackageName(QStringLiteral("c++utilities")));
        QVERIFY(validPackageName(QStringLiteral("python-zope.interface")));
        QVERIFY(!validPackageName(QString()));
        QVERIFY(!validPackageName(QStringLiteral("-rf")));
        QVERIFY(!validPackageName(QStringLiteral(".hidden")));
        QVERIFY(!validPackageName(QStringLiteral("a/b")));
        QVERIFY(!validPackageName(QStringLiteral("../../etc/passwd")));
        QVERIFY(!validPackageName(QStringLiteral("name with space")));
        QVERIFY(!validPackageName(QStringLiteral("a;b")));
        QVERIFY(!validPackageName(QString(300, QLatin1Char('a'))));
    }

    void removesExactlyTheRequestedPackages()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app")},
                           {QStringLiteral("other")},
                           {QStringLiteral("libdep"), QStringLiteral("1.0-1"), {}, {}, false}}));
        QVERIFY(s.installed(QStringLiteral("app")) && QFile::exists(s.file(QStringLiteral("usr/bin/app"))));

        int lastProgress = -1;
        s.ctx.progress = [&](int p) { lastProgress = p; };
        const Result r = removePackages(s.ctx, {QStringLiteral("app")}, false);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.affected, QStringList{QStringLiteral("app")});
        QVERIFY(!s.installed(QStringLiteral("app")));
        QVERIFY(!QFile::exists(s.file(QStringLiteral("usr/bin/app"))));
        QVERIFY(s.installed(QStringLiteral("other")) && s.installed(QStringLiteral("libdep")));
        QVERIFY(QFile::exists(s.file(QStringLiteral("usr/bin/other"))));
        QCOMPARE(lastProgress, 100);
        QVERIFY(!s.log.filter(QStringLiteral("removing")).isEmpty());
        QVERIFY(QFile::exists(s.ctx.logFile)); // pacman.log is written, so Wrangler's own watcher sees the change
    }

    void refusesToBreakADependency()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app"), QStringLiteral("1.0-1"), {QStringLiteral("libdep")}},
                           {QStringLiteral("libdep"), QStringLiteral("1.0-1"), {}, {}, false}}));
        const Result r = removePackages(s.ctx, {QStringLiteral("libdep")}, false);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QStringLiteral("app")), qPrintable(r.error));
        QVERIFY(s.installed(QStringLiteral("libdep")));
        QVERIFY(QFile::exists(s.file(QStringLiteral("usr/bin/libdep"))));

        // Removing the pair in one transaction is fine, as the cleanup page does for orphan chains.
        const Result both = removePackages(s.ctx, {QStringLiteral("app"), QStringLiteral("libdep")}, false);
        QVERIFY2(both.ok, qPrintable(both.error));
        QVERIFY(!s.installed(QStringLiteral("app")) && !s.installed(QStringLiteral("libdep")));
    }

    void holdPackagesFromAnIncludedFileAreRespected()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("pacman-conf")).isEmpty()) {
            QSKIP("pacman-conf is not installed");
        }
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app")}}));
        const QString extra = QFileInfo(s.ctx.confFile).absolutePath() + QStringLiteral("/hold.conf");
        QFile inc(extra);
        QVERIFY(inc.open(QIODevice::WriteOnly));
        inc.write("HoldPkg = app\n");
        inc.close();
        QFile conf(s.ctx.confFile);
        QVERIFY(conf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        conf.write("[options]\nHoldPkg = pacman glibc\nInclude = " + extra.toUtf8() + "\n");
        conf.close();
        QVERIFY(holdPackages(s.ctx).contains(QStringLiteral("app")));
        const Result r = removePackages(s.ctx, {QStringLiteral("app")}, false);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("HoldPkg")));
        QVERIFY(s.installed(QStringLiteral("app")));
    }

    void refusesHoldPackagesUnknownNamesAndBadInput()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("glibc")}, {QStringLiteral("app")}}));
        Result r = removePackages(s.ctx, {QStringLiteral("glibc")}, false);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("HoldPkg")));
        QVERIFY(s.installed(QStringLiteral("glibc")));

        QVERIFY(!removePackages(s.ctx, {QStringLiteral("not-installed")}, false).ok);
        QVERIFY(!removePackages(s.ctx, {}, false).ok);
        QVERIFY(!removePackages(s.ctx, {QStringLiteral("../etc")}, false).ok);
        QVERIFY(!removePackages(s.ctx, {QStringLiteral("app"), QStringLiteral("-Rc")}, false).ok);
        QVERIFY(s.installed(QStringLiteral("app"))); // a bad entry anywhere means nothing is removed
    }

    void modifiedConfigFilesSurviveUnlessAskedOtherwise()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("keeper")}}));
        QFile cfg(s.file(QStringLiteral("etc/keeper.conf")));
        QVERIFY(cfg.open(QIODevice::WriteOnly));
        cfg.write("my own edits\n");
        cfg.close();
        QVERIFY(removePackages(s.ctx, {QStringLiteral("keeper")}, false).ok);
        QVERIFY2(QFile::exists(s.file(QStringLiteral("etc/keeper.conf.pacsave"))),
                 "edited config should be kept as .pacsave");

        QVERIFY(s.install({{QStringLiteral("wiper")}}));
        QFile cfg2(s.file(QStringLiteral("etc/wiper.conf")));
        QVERIFY(cfg2.open(QIODevice::WriteOnly));
        cfg2.write("my own edits\n");
        cfg2.close();
        QVERIFY(removePackages(s.ctx, {QStringLiteral("wiper")}, true).ok); // "also config"
        QVERIFY(!QFile::exists(s.file(QStringLiteral("etc/wiper.conf.pacsave"))));
        QVERIFY(!QFile::exists(s.file(QStringLiteral("etc/wiper.conf"))));
    }

    void waitsWhenAnotherPackageManagerHoldsTheLock()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app")}}));
        QFile lock(lockFilePath(s.ctx));
        QVERIFY(lock.open(QIODevice::WriteOnly));
        lock.close();
        QVERIFY(lockHeld(s.ctx));
        const Result r = removePackages(s.ctx, {QStringLiteral("app")}, false);
        QVERIFY(!r.ok);
        QVERIFY2(r.busy, qPrintable(r.error));
        QVERIFY(s.installed(QStringLiteral("app")));
        QVERIFY(QFile::remove(lockFilePath(s.ctx)));
        QVERIFY(removePackages(s.ctx, {QStringLiteral("app")}, false).ok);
    }

    void changesInstallReason()
    {
        ScratchRoot s;
        QVERIFY(s.install({{QStringLiteral("app")}, {QStringLiteral("dep"), QStringLiteral("1.0-1"), {}, {}, false}}));
        QCOMPARE(s.reason(QStringLiteral("app")), 0);
        QCOMPARE(s.reason(QStringLiteral("dep")), 1);
        QVERIFY(setReason(s.ctx, {QStringLiteral("dep")}, true).ok);
        QCOMPARE(s.reason(QStringLiteral("dep")), 0);
        QVERIFY(setReason(s.ctx, {QStringLiteral("app")}, false).ok);
        QCOMPARE(s.reason(QStringLiteral("app")), 1);
        QVERIFY(!setReason(s.ctx, {QStringLiteral("missing")}, true).ok);
        QVERIFY(!setReason(s.ctx, {QStringLiteral("a b")}, true).ok);
    }

    void cacheCleaningKeepsNewestAndInstalledVersions()
    {
        ScratchRoot s;
        QVERIFY(
            s.install({{QStringLiteral("foo"), QStringLiteral("1.1-1")}})); // installed is an OLD version on purpose
        auto touch = [&](const QString &name, int bytes = 100) {
            QFile f(s.ctx.cacheDir + QLatin1Char('/') + name);
            f.open(QIODevice::WriteOnly);
            f.write(QByteArray(bytes, 'x'));
        };
        for (const char *v : {"1.0-1", "1.1-1", "1.2-1", "1.3-1"}) {
            touch(QStringLiteral("foo-%1-any.pkg.tar.zst").arg(QLatin1String(v)));
            touch(QStringLiteral("foo-%1-any.pkg.tar.zst.sig").arg(QLatin1String(v)), 10);
        }
        touch(QStringLiteral("gone-2.0-1-any.pkg.tar.zst"), 500);
        touch(QStringLiteral("notes.txt"));

        QCOMPARE(cacheFiles(s.ctx).size(), 5);
        QList<CacheFile> plan = cacheCleanPlan(s.ctx, 2, false);
        QStringList names;
        for (const CacheFile &c : plan) {
            names << QFileInfo(c.path).fileName();
        }
        // keep the 2 newest (1.3, 1.2) and the installed 1.1; only 1.0 goes. Uninstalled "gone" stays.
        QCOMPARE(names, QStringList{QStringLiteral("foo-1.0-1-any.pkg.tar.zst")});

        plan = cacheCleanPlan(s.ctx, 2, true);
        QCOMPARE(plan.size(), 2);
        QVERIFY(QFileInfo(plan.last().path).fileName().startsWith(QLatin1String("gone-")) ||
                QFileInfo(plan.first().path).fileName().startsWith(QLatin1String("gone-")));

        QStringList paths;
        for (const CacheFile &c : plan) {
            paths << c.path;
        }
        const Result r = removeCacheFiles(s.ctx, paths);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!QFile::exists(s.ctx.cacheDir + QStringLiteral("/foo-1.0-1-any.pkg.tar.zst")));
        QVERIFY2(!QFile::exists(s.ctx.cacheDir + QStringLiteral("/foo-1.0-1-any.pkg.tar.zst.sig")),
                 "the signature goes with its package");
        QVERIFY(QFile::exists(s.ctx.cacheDir + QStringLiteral("/foo-1.1-1-any.pkg.tar.zst")));
        QVERIFY(QFile::exists(s.ctx.cacheDir + QStringLiteral("/notes.txt")));
    }

    void cacheDeletionOnlyAcceptsPackageFilesInTheCache()
    {
        ScratchRoot s;
        const QString outside = s.dir.path() + QStringLiteral("/victim-1.0-1-any.pkg.tar.zst");
        QFile o(outside);
        o.open(QIODevice::WriteOnly);
        o.write("x");
        o.close();
        QFile n(s.ctx.cacheDir + QStringLiteral("/notes.txt"));
        n.open(QIODevice::WriteOnly);
        n.close();
        const QString link = s.ctx.cacheDir + QStringLiteral("/link-1.0-1-any.pkg.tar.zst");
        QVERIFY(QFile::link(outside, link));

        QVERIFY(!removeCacheFiles(s.ctx, {outside}).ok); // outside the cache
        QVERIFY(!removeCacheFiles(s.ctx, {s.ctx.cacheDir + QStringLiteral("/../victim-1.0-1-any.pkg.tar.zst")})
                     .ok);                                    // traversal
        QVERIFY(!removeCacheFiles(s.ctx, {n.fileName()}).ok); // not a package file
        QVERIFY(!removeCacheFiles(s.ctx, {link}).ok);         // symlink
        QVERIFY(QFile::exists(outside));
    }
};

QTEST_GUILESS_MAIN(AlpmOpsTest)
#include "tst_alpmops.moc"

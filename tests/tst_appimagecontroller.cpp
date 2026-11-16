// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppImageFixtures.h"
#include "appimage/AppImageController.h"
#include <QUrl>

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

// The QML-facing facade, against a sandbox: nothing outside the temporary folder is touched.
class AppImageControllerTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_root;

    // Waits for the next operationFinished and returns {ok, message, path}.
    static QVariantList next(QSignalSpy &spy)
    {
        if (spy.isEmpty()) {
            spy.wait(15000);
        }
        return spy.isEmpty() ? QVariantList{} : spy.takeFirst();
    }

  private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("mksquashfs")).isEmpty()) {
            QSKIP("squashfs-tools not installed");
        }
    }

    void importIntegrateUpdateStateAndRemove()
    {
        const AppImagePaths paths = AppImagePaths::sandbox(m_root.path());
        const QString stray =
            fixtures::buildAppImage(m_root.path(), paths.scanFolders.at(1), QStringLiteral("Demo.AppImage"),
                                    QStringLiteral("Demo App"), QStringLiteral("1.0"), "x");
        QVERIFY(!stray.isEmpty());

        AppImageController c(paths);
        QSignalSpy done(&c, &AppImageController::operationFinished);
        QSignalSpy items(&c, &AppImageController::itemsChanged);

        // The stray folder is reported as a suggestion.
        c.refresh();
        QVERIFY(items.wait(15000));
        QCOMPARE(c.suggestions().size(), 1);
        QCOMPARE(c.items().size(), 0);

        c.importFile(stray, true);
        QVariantList r = next(done);
        QCOMPARE(r.at(0).toString(), QStringLiteral("import"));
        QVERIFY2(r.at(1).toBool(), qPrintable(r.at(2).toString()));
        const QString app = r.at(3).toString();
        QVERIFY(app.startsWith(QDir(paths.library).absolutePath()));
        QTRY_COMPARE_WITH_TIMEOUT(c.items().size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(c.suggestions().size(), 0, 15000);

        // Integration toggles are reflected by state() and survive a revision bump.
        QCOMPARE(c.state(app).value(QStringLiteral("inMenu")).toBool(), false);
        c.setInMenu(app, true);
        r = next(done);
        QVERIFY2(r.at(1).toBool(), qPrintable(r.at(2).toString()));
        QCOMPARE(c.state(app).value(QStringLiteral("inMenu")).toBool(), true);
        c.setShortcut(app, true);
        QVERIFY(next(done).at(1).toBool());
        c.setAutostart(app, true);
        QVERIFY(next(done).at(1).toBool());
        const QVariantMap st = c.state(app);
        QVERIFY(st.value(QStringLiteral("hasShortcut")).toBool() && st.value(QStringLiteral("autostart")).toBool());

        // Launch options, with newline-separated environment text from the QML text area.
        c.saveSettings(app, QStringLiteral("--fast"), QStringLiteral("A=1\nnot-a-pair\n  B=2  \n"), false);
        QVERIFY(next(done).at(1).toBool());
        QCOMPARE(c.state(app).value(QStringLiteral("args")).toString(), QStringLiteral("--fast"));
        QCOMPARE(c.state(app).value(QStringLiteral("env")).toString(), QStringLiteral("A=1\nB=2"));

        // Update check without update info is a clean failure, never a crash or a network call.
        QSignalSpy checked(&c, &AppImageController::updateChecked);
        c.checkUpdate(app);
        QCOMPARE(checked.count(), 1);
        QVERIFY(!checked.first().at(1).toMap().value(QStringLiteral("ok")).toBool());
        c.update(app); // no available check: refused
        QVERIFY(!next(done).at(1).toBool());

        // The UI's view of the same state comes from a background worker, then from the cache.
        c.cachedState(app); // starts the background read
        QSignalSpy rev(&c, &AppImageController::revisionChanged);
        QTRY_VERIFY_WITH_TIMEOUT(!c.cachedState(app).value(QStringLiteral("loading")).toBool(), 15000);
        QCOMPARE(c.cachedState(app).value(QStringLiteral("args")).toString(), QStringLiteral("--fast"));
        QVERIFY(rev.count() > 0);

        // The removal plan can also be worked out in the background.
        QSignalSpy planned(&c, &AppImageController::removalPlanReady);
        c.requestRemovalPlan(app);
        QVERIFY(planned.wait(15000));
        QCOMPARE(planned.first().at(0).toString(), app);
        QVERIFY(planned.first().at(1).toMap().value(QStringLiteral("files")).toStringList().contains(app));

        // Removal: review first, nothing is removed by planning.
        const QVariantMap plan = c.planRemoval(app);
        QVERIFY(plan.value(QStringLiteral("files")).toStringList().contains(app));
        QVERIFY(QFile::exists(app));
        c.remove(app, {});
        r = next(done);
        QVERIFY2(r.at(1).toBool(), qPrintable(r.at(2).toString()));
        QVERIFY(!QFile::exists(app));
        QVERIFY(!c.state(app).value(QStringLiteral("inMenu")).toBool());
    }

    void changingTheLibraryMovesFilesAndUpdatesTheScanFolders()
    {
        const QString root = m_root.path() + QStringLiteral("/lib");
        const AppImagePaths paths = AppImagePaths::sandbox(root);
        QDir().mkpath(paths.library);
        const QString img = fixtures::buildAppImage(m_root.path(), paths.library, QStringLiteral("Mv.AppImage"),
                                                    QStringLiteral("Mv App"), QStringLiteral("1.0"), "mv");
        QVERIFY(!img.isEmpty());
        AppImageController c(paths);
        QSignalSpy done(&c, &AppImageController::operationFinished);
        QSignalSpy lib(&c, &AppImageController::libraryChanged);
        QSignalSpy progress(&c, &AppImageController::libraryMoveProgress);

        const QString target = root + QStringLiteral("/Moved");
        // The folder dialog hands back a URL; the plan reads it and reports what would move.
        const QVariantMap plan = c.planLibraryChange(QUrl::fromLocalFile(target).toString());
        QVERIFY2(plan.value(QStringLiteral("ok")).toBool(), qPrintable(plan.value(QStringLiteral("error")).toString()));
        QCOMPARE(plan.value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(plan.value(QStringLiteral("folder")).toString(), target);
        QVERIFY(!c.planLibraryChange(c.library()).value(QStringLiteral("ok")).toBool());

        c.changeLibrary(target, true);
        const QVariantList r = next(done);
        QCOMPARE(r.at(0).toString(), QStringLiteral("library"));
        QVERIFY2(r.at(1).toBool(), qPrintable(r.at(2).toString()));
        QCOMPARE(lib.size(), 1);
        QVERIFY(!progress.isEmpty());
        QCOMPARE(c.library(), target);
        QCOMPARE(c.scanFolders().first(), target);
        QVERIFY(QFile::exists(target + QStringLiteral("/Mv.AppImage")));
        QVERIFY(!QFile::exists(img));
        QTRY_COMPARE_WITH_TIMEOUT(c.items().size(), 1, 15000);
    }

    void discardOnlyTouchesStrayAppImages()
    {
        const AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/d"));
        AppImageController c(paths);
        QDir().mkpath(paths.scanFolders.at(1));
        const QString stray = fixtures::buildAppImage(m_root.path(), paths.scanFolders.at(1),
                                                      QStringLiteral("Dup.AppImage"), QStringLiteral("Dup"));
        const QString notes = paths.scanFolders.at(1) + QStringLiteral("/notes.txt");
        QFile f(notes);
        f.open(QIODevice::WriteOnly);
        f.write("keep me");
        f.close();
        const QString outside = m_root.path() + QStringLiteral("/outside.AppImage");
        QFile::copy(stray, outside);

        QVERIFY(!c.discardDuplicate(notes));   // not an AppImage
        QVERIFY(!c.discardDuplicate(outside)); // not in a scanned folder
        QVERIFY(QFile::exists(notes) && QFile::exists(outside));
        QVERIFY(c.discardDuplicate(stray));
        QVERIFY(!QFile::exists(stray));
    }

    void healthCheckReportsAndFixes()
    {
        const AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/h"));
        const QString noexec = fixtures::buildAppImage(m_root.path(), paths.library, QStringLiteral("NoExec.AppImage"),
                                                       QStringLiteral("NoExec"));
        AppImageController c(paths);
        QSignalSpy issues(&c, &AppImageController::issuesChanged);
        c.checkHealth();
        QVERIFY(issues.wait(15000));
        QCOMPARE(c.issues().size(), 1);
        QSignalSpy done(&c, &AppImageController::operationFinished);
        c.fixAllIssues();
        QVERIFY(next(done).at(1).toBool());
        QVERIFY(QFileInfo(noexec).isExecutable());
        QTRY_COMPARE_WITH_TIMEOUT(c.issues().size(), 0, 15000);
    }

    void fixingAnIssueThatIsGoneDoesNothing()
    {
        const AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/h3"));
        QDir().mkpath(paths.applications);
        AppImageController c(paths);
        QSignalSpy done(&c, &AppImageController::operationFinished);
        c.fixIssue(paths.applications + QStringLiteral("/not-a-problem.desktop"));
        QVERIFY(done.wait(15000));
        QVERIFY(done.first().at(1).toBool());
        QVERIFY(done.first().at(2).toString().contains(QStringLiteral("no longer")));
    }

    void fixAllNeverDeletesLaunchersSomeoneElseWrote()
    {
        const AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/h2"));
        QDir().mkpath(paths.library);
        QDir().mkpath(paths.applications);
        const QString foreign = paths.applications + QStringLiteral("/mine.desktop");
        QFile f(foreign);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[Desktop Entry]\nType=Application\nName=Mine\nExec=" + paths.library.toUtf8() + "/Gone.AppImage\n");
        f.close();
        AppImageController c(paths);
        QSignalSpy issues(&c, &AppImageController::issuesChanged);
        c.checkHealth();
        QVERIFY(issues.wait(15000));
        QCOMPARE(c.issues().size(), 1); // reported...
        QSignalSpy done(&c, &AppImageController::operationFinished);
        c.fixAllIssues();
        QVERIFY(done.wait(15000));
        QVERIFY(QFile::exists(foreign)); // ...but "fix all" leaves it for the user to decide
    }
};

QTEST_GUILESS_MAIN(AppImageControllerTest)
#include "tst_appimagecontroller.moc"

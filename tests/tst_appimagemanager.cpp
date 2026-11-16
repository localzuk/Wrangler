// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppImageFixtures.h"
#include "appimage/AppImageInfo.h"
#include "appimage/AppImageManager.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <unistd.h>

using namespace Wrangler;

namespace
{
using fixtures::elfStub;
} // namespace

class AppImageManagerTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_root;
    QString m_scratch;
    int m_counter = 0;

    AppImagePaths paths() const
    {
        AppImagePaths p = AppImagePaths::sandbox(m_root.path());
        return p;
    }

    // Builds a real AppImage (stub + squashfs) in `dir`. `payload` makes two images differ.
    QString makeAppImage(const QString &dir, const QString &fileName, const QString &appName,
                         const QString &version = QStringLiteral("1.2"), const QByteArray &payload = {},
                         const QByteArray &updInfo = {})
    {
        const QString work = m_scratch + QStringLiteral("/sq%1").arg(++m_counter);
        QDir().mkpath(work + QStringLiteral("/usr/share/applications"));
        QFile d(work + QStringLiteral("/usr/share/applications/app.desktop"));
        d.open(QIODevice::WriteOnly);
        d.write(QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nComment=Test "
                               "comment\nExec=AppRun\nIcon=testicon\nCategories=Graphics;\nX-AppImage-Version=%2\n")
                    .arg(appName, version)
                    .toUtf8());
        d.close();
        QImage img(64, 48, QImage::Format_ARGB32);
        img.fill(Qt::red);
        img.save(work + QStringLiteral("/testicon.png"));
        QFile pl(work + QStringLiteral("/payload.bin"));
        pl.open(QIODevice::WriteOnly);
        pl.write(payload);
        pl.close();
        QFile::link(QStringLiteral("usr/share/applications/app.desktop"), work + QStringLiteral("/app.desktop"));

        const QString sq = work + QStringLiteral(".sqfs");
        QProcess p;
        p.start(QStringLiteral("mksquashfs"),
                {work, sq, QStringLiteral("-noappend"), QStringLiteral("-quiet"), QStringLiteral("-no-progress")});
        if (!p.waitForFinished(30000) || p.exitCode() != 0) {
            qWarning("mksquashfs failed: %s", p.readAllStandardError().constData());
            return {};
        }
        QFile s(sq);
        s.open(QIODevice::ReadOnly);
        QDir().mkpath(dir);
        const QString out = dir + QLatin1Char('/') + fileName;
        QFile f(out);
        f.open(QIODevice::WriteOnly);
        f.write(elfStub(updInfo));
        f.write(s.readAll());
        f.close();
        QFile::setPermissions(out, QFile::ReadOwner | QFile::WriteOwner); // not executable on purpose
        return out;
    }

    static QString read(const QString &path)
    {
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        return QString::fromUtf8(f.readAll());
    }

  private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("mksquashfs")).isEmpty() ||
            QStandardPaths::findExecutable(QStringLiteral("unsquashfs")).isEmpty()) {
            QSKIP("squashfs-tools not installed");
        }
        m_scratch = m_root.path() + QStringLiteral("/scratch");
        QDir().mkpath(m_scratch);
    }

    void execQuoting()
    {
        QCOMPARE(AppImageManager::execQuote(QStringLiteral("/a/b.AppImage")), QStringLiteral("/a/b.AppImage"));
        QCOMPARE(AppImageManager::execQuote(QStringLiteral("/a b/c.AppImage")), QStringLiteral("\"/a b/c.AppImage\""));
        QVERIFY(AppImageManager::execQuote(QStringLiteral("/a\"b/c")).startsWith(QLatin1Char('"')));
        QCOMPARE(AppImageManager::slug(QStringLiteral("GitHub Copilot!")), QStringLiteral("github-copilot"));
        // A percent sign is never read as a field code; a newline never ends the Exec line.
        QCOMPARE(AppImageManager::execQuote(QStringLiteral("/a/App%20x.AppImage")),
                 QStringLiteral("/a/App%%20x.AppImage"));
        QVERIFY(!AppImageManager::execQuote(QStringLiteral("/a/b\nExec=evil")).contains(QLatin1Char('\n')));
    }

    void twoAppImagesWithTheSameNameKeepTheirOwnLaunchers()
    {
        AppImageManager m(AppImagePaths::sandbox(m_root.path() + QStringLiteral("/twins")));
        const QString a = makeAppImage(m.paths().library, QStringLiteral("TwinA.AppImage"), QStringLiteral("Twin"));
        const QString b = makeAppImage(m.paths().library, QStringLiteral("TwinB.AppImage"), QStringLiteral("Twin"),
                                       QStringLiteral("2.0"), "different");
        QVERIFY(m.addToMenu(a).ok);
        QVERIFY(m.addToMenu(b).ok);
        const QString idA = m.state(a).id, idB = m.state(b).id;
        QCOMPARE(idA, QStringLiteral("twin"));
        QCOMPARE(idB, QStringLiteral("twin-2"));
        QVERIFY(m.state(a).inMenu && m.state(b).inMenu);

        // Settings and removal stay with their own app.
        AppSettings s;
        s.args = QStringLiteral("--only-b");
        QVERIFY(m.setSettings(b, s).ok);
        QVERIFY(m.settings(a).args.isEmpty());
        QVERIFY(m.remove(m.planRemoval(b), {}).ok);
        QVERIFY(m.state(a).inMenu);
        QVERIFY(m.settings(a).args.isEmpty());
        QDirIterator icons(m.paths().icons, {QStringLiteral("wrangler-appimage-twin.*")}, QDir::Files,
                           QDirIterator::Subdirectories);
        QVERIFY(icons.hasNext()); // A's icon is still there
    }

    void aFileNameWithANewlineCannotAddLinesToALauncher()
    {
        AppImageManager m(AppImagePaths::sandbox(m_root.path() + QStringLiteral("/newline")));
        const QString img =
            makeAppImage(m.paths().library, QStringLiteral("Odd\nExec=evil.AppImage"), QStringLiteral("Odd"));
        const OpResult r = m.addToMenu(img);
        QVERIFY2(r.ok, qPrintable(r.message));
        QFile f(r.path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        int execLines = 0;
        for (const QString &l : lines) {
            execLines += l.startsWith(QLatin1String("Exec="));
        }
        QCOMPARE(execLines, 1);
        QVERIFY(m.state(img).inMenu); // and it is still recognised as this AppImage's launcher
    }

    void readsUpdateInformationFromTheElfSection()
    {
        const QString f =
            makeAppImage(m_scratch, QStringLiteral("upd.AppImage"), QStringLiteral("Upd"), QStringLiteral("1"), {},
                         "gh-releases-zsync|someone|thing|latest|Thing-*x86_64.AppImage.zsync");
        QVERIFY(!f.isEmpty());
        QCOMPARE(readUpdateInformation(f),
                 QStringLiteral("gh-releases-zsync|someone|thing|latest|Thing-*x86_64.AppImage.zsync"));
        const QString g = makeAppImage(m_scratch, QStringLiteral("noupd.AppImage"), QStringLiteral("NoUpd"));
        QCOMPARE(readUpdateInformation(g), QString());
        QCOMPARE(appImageType(g), 2);
        const AppImageInfo info = readAppImageInfo(g, true);
        QVERIFY(info.valid);
        QCOMPARE(info.desktop.name, QStringLiteral("NoUpd"));
        QCOMPARE(info.desktop.appImageVersion, QStringLiteral("1.2"));
        QVERIFY(!info.iconData.isEmpty());
        QCOMPARE(info.iconSuffix, QStringLiteral("png"));
    }

    void importMovesMakesExecutableAndDeduplicates()
    {
        AppImageManager m(paths());
        const QString downloads = m_root.path() + QStringLiteral("/Downloads");
        const QString src = makeAppImage(downloads, QStringLiteral("tool.AppImage"), QStringLiteral("Tool"),
                                         QStringLiteral("1"), "aaa");

        const QString twin = downloads + QStringLiteral("/tool-copy.AppImage");
        QVERIFY(QFile::copy(src, twin)); // a byte-for-byte copy

        ImportResult r = m.importFile(src, true);
        QCOMPARE(r.status, ImportResult::Imported);
        QVERIFY(QFileInfo(r.path).isExecutable());
        QVERIFY2(!QFile::exists(src), "move should remove the original");
        QCOMPARE(QFileInfo(r.path).dir().absolutePath(), QFileInfo(m.paths().library).absoluteFilePath());

        // Identical content again: not imported twice.
        const ImportResult dup = m.importFile(twin, true);
        QCOMPARE(dup.status, ImportResult::AlreadyInLibrary);
        QCOMPARE(dup.path, r.path);
        QVERIFY2(QFile::exists(twin), "a duplicate is left for the user to decide about");

        // Same file name, different content: kept under a unique name, nothing overwritten.
        const QString other = makeAppImage(downloads, QStringLiteral("tool.AppImage"), QStringLiteral("Tool"),
                                           QStringLiteral("2"), "bbb");
        const ImportResult second = m.importFile(other, false);
        QCOMPARE(second.status, ImportResult::Imported);
        QVERIFY(second.path != r.path);
        QVERIFY(QFile::exists(other)); // copy mode keeps the source

        const QString text = m_root.path() + QStringLiteral("/Downloads/readme.txt");
        QFile t(text);
        t.open(QIODevice::WriteOnly);
        t.write("hello");
        t.close();
        QCOMPARE(m.importFile(text).status, ImportResult::Failed);
    }

    void menuShortcutAutostartAndIcons()
    {
        AppImageManager m(paths());
        const QString lib = m.paths().library;
        const QString img = makeAppImage(lib + QStringLiteral("/sub dir"), QStringLiteral("My Tool.AppImage"),
                                         QStringLiteral("My Tool"));
        QVERIFY(!QFileInfo(img).isExecutable());

        const OpResult add = m.addToMenu(img);
        QVERIFY2(add.ok, qPrintable(add.message));
        QVERIFY(QFileInfo(img).isExecutable()); // adding to the menu fixes +x
        const QString launcher = read(add.path);
        QVERIFY(launcher.contains(QStringLiteral("X-Wrangler-Managed=true")));
        QVERIFY(launcher.contains(QStringLiteral("Exec=\"%1\" %U").arg(img))); // path with spaces is quoted
        QVERIFY(launcher.contains(QStringLiteral("Icon=wrangler-appimage-my-tool")));
        QVERIFY(launcher.contains(QStringLiteral("Categories=Graphics;")));
        QVERIFY(QFile::exists(m.paths().icons + QStringLiteral("/64x64/apps/wrangler-appimage-my-tool.png")));

        QVERIFY(m.state(img).inMenu);
        QVERIFY(!m.state(img).hasShortcut);

        QVERIFY(m.setShortcut(img, true).ok);
        const QString shortcut = m.paths().desktop + QStringLiteral("/wrangler-appimage-my-tool.desktop");
        QVERIFY(QFileInfo(shortcut).isExecutable()); // Plasma only trusts executable shortcuts
        QVERIFY(m.setAutostart(img, true).ok);
        const QString auto_ = m.paths().autostart + QStringLiteral("/wrangler-appimage-my-tool.desktop");
        QVERIFY(read(auto_).contains(QStringLiteral("X-GNOME-Autostart-enabled=true")));
        const IntegrationState st = m.state(img);
        QVERIFY(st.inMenu && st.hasShortcut && st.autostart);

        // Icons stay while anything still uses them.
        QVERIFY(m.removeFromMenu(img).ok);
        QVERIFY(!m.state(img).inMenu);
        QVERIFY(QFile::exists(m.paths().icons + QStringLiteral("/64x64/apps/wrangler-appimage-my-tool.png")));
        QVERIFY(m.setShortcut(img, false).ok);
        QVERIFY(m.setAutostart(img, false).ok);
        QVERIFY(!QFile::exists(m.paths().icons + QStringLiteral("/64x64/apps/wrangler-appimage-my-tool.png")));
        QVERIFY(!QFile::exists(shortcut) && !QFile::exists(auto_));
    }

    void argsAndEnvironmentAreAppliedToLaunchers()
    {
        AppImageManager m(paths());
        const QString img = makeAppImage(m.paths().library, QStringLiteral("env.AppImage"), QStringLiteral("Env App"));
        QVERIFY(m.addToMenu(img).ok);
        AppSettings s;
        s.args = QStringLiteral("--no-sandbox --flag");
        s.env = {QStringLiteral("FOO=bar"), QStringLiteral("QT_QPA_PLATFORM=xcb")};
        const OpResult r = m.setSettings(img, s);
        QVERIFY2(r.ok, qPrintable(r.message));
        const QString launcher = read(m.paths().applications + QStringLiteral("/wrangler-appimage-env-app.desktop"));
        QVERIFY2(launcher.contains(
                     QStringLiteral("Exec=env FOO=bar QT_QPA_PLATFORM=xcb %1 --no-sandbox --flag %U").arg(img)),
                 qPrintable(launcher));
        QCOMPARE(m.settings(img).args, s.args);
        QCOMPARE(m.settings(img).env, s.env);
    }

    void removalPlanListsFilesAndOnlyRemovesChosenFolders()
    {
        AppImageManager m(paths());
        const QString img =
            makeAppImage(m.paths().library, QStringLiteral("Cleanup.AppImage"), QStringLiteral("Cleanup Me"));
        QVERIFY(m.addToMenu(img).ok);
        const QString cfgDir = m_root.path() + QStringLiteral("/config/cleanup-me");
        const QString shareDir = m_root.path() + QStringLiteral("/share/CleanupMe");
        const QString unrelated = m_root.path() + QStringLiteral("/config/other-app");
        for (const QString &d : {cfgDir, shareDir, unrelated}) {
            QDir().mkpath(d);
            QFile f(d + QStringLiteral("/data"));
            f.open(QIODevice::WriteOnly);
            f.write("12345");
        }

        const RemovalPlan plan = m.planRemoval(img);
        QVERIFY(plan.files.contains(img));
        QVERIFY(plan.files.contains(m.paths().applications + QStringLiteral("/wrangler-appimage-cleanup-me.desktop")));
        QStringList related;
        for (const RelatedDir &d : plan.related) {
            related << d.path;
            QCOMPARE(d.size, qint64(5));
        }
        QVERIFY(related.contains(cfgDir) && related.contains(shareDir));
        QVERIFY(!related.contains(unrelated));

        // The user ticks one folder, and tries to sneak in something that is not part of the plan.
        const OpResult r = m.remove(plan, {cfgDir, unrelated});
        QVERIFY(r.ok);
        QVERIFY(!QFile::exists(img));
        QVERIFY(!QFile::exists(m.paths().applications + QStringLiteral("/wrangler-appimage-cleanup-me.desktop")));
        QVERIFY(!QFile::exists(cfgDir));
        QVERIFY2(QFile::exists(shareDir), "unticked related folder must survive");
        QVERIFY2(QFile::exists(unrelated), "paths outside the plan must never be removed");
        QVERIFY(!QFile::exists(m.paths().icons + QStringLiteral("/64x64/apps/wrangler-appimage-cleanup-me.png")));
    }

    void healthCheckFindsAndFixesBrokenLaunchers()
    {
        AppImageManager m(paths());
        const QString img =
            makeAppImage(m.paths().library, QStringLiteral("Health.AppImage"), QStringLiteral("Health App"));
        QVERIFY(m.addToMenu(img).ok);
        QVERIFY(m.healthCheck().isEmpty());

        // Ours: the AppImage disappears.
        QVERIFY(QFile::remove(img));
        // Not ours: another tool's launcher pointing at a missing AppImage.
        const QString foreign = m.paths().applications + QStringLiteral("/someone-else.desktop");
        QFile f(foreign);
        f.open(QIODevice::WriteOnly);
        f.write("[Desktop Entry]\nType=Application\nName=Other\nExec=" + m.paths().library.toUtf8() +
                "/Other.AppImage %U\n");
        f.close();
        // And one pointing into a folder that is not there at all, like an unplugged drive: not reported.
        QFile offline(m.paths().applications + QStringLiteral("/on-usb-stick.desktop"));
        offline.open(QIODevice::WriteOnly);
        offline.write("[Desktop Entry]\nType=Application\nName=Usb\nExec=/run/media/nobody/STICK/Usb.AppImage %U\n");
        offline.close();
        // And an AppImage that lost its executable bit.
        const QString noexec =
            makeAppImage(m.paths().library, QStringLiteral("noexec.AppImage"), QStringLiteral("NoExec"));

        const QList<HealthIssue> issues = m.healthCheck();
        int broken = 0, brokenForeign = 0, notExec = 0;
        for (const HealthIssue &i : issues) {
            if (i.kind == HealthIssue::BrokenLauncher) {
                (i.managed ? broken : brokenForeign)++;
            } else if (i.path == noexec) {
                ++notExec;
            }
        }
        QCOMPARE(broken, 1);
        QCOMPARE(brokenForeign, 1);
        QCOMPARE(notExec, 1);
        QCOMPARE(issues.size(), 3); // the launcher on the missing drive is left alone

        for (const HealthIssue &i : issues) {
            QVERIFY(m.fix(i).ok);
        }
        QVERIFY(m.healthCheck().isEmpty());
        QVERIFY(QFileInfo(noexec).isExecutable());
    }

    void updateKeepsThePreviousVersionAndRollsBack()
    {
        AppImageManager m(paths());
        const QString v1 = makeAppImage(m.paths().library, QStringLiteral("App-1.AppImage"),
                                        QStringLiteral("Updatable"), QStringLiteral("1"), "one");
        QVERIFY(m.addToMenu(v1).ok);
        QVERIFY(m.setShortcut(v1, true).ok);
        AppSettings s;
        s.args = QStringLiteral("--keep-me");
        QVERIFY(m.setSettings(v1, s).ok);

        const QString downloaded = makeAppImage(m.paths().updateDir(), QStringLiteral("App-2.AppImage.part"),
                                                QStringLiteral("Updatable"), QStringLiteral("2"), "two");
        const OpResult up = m.installUpdate(v1, downloaded, QStringLiteral("App-2.AppImage"),
                                            QStringLiteral("App-2.AppImage"), 1234, QStringLiteral("v2"));
        QVERIFY2(up.ok, qPrintable(up.message));
        const QString v2 = m.paths().library + QStringLiteral("/App-2.AppImage");
        QCOMPARE(up.path, v2);
        QVERIFY(!QFile::exists(v1));
        QVERIFY(QFileInfo(v2).isExecutable());
        QVERIFY(m.state(v2).inMenu && m.state(v2).hasShortcut); // launchers follow the new file
        const QString launcher = read(m.paths().applications + QStringLiteral("/wrangler-appimage-updatable.desktop"));
        QVERIFY(launcher.contains(v2) && !launcher.contains(v1));
        QVERIFY(launcher.contains(QStringLiteral("--keep-me"))); // settings survive
        QVERIFY(!m.previousVersion(v2).isEmpty());
        QCOMPARE(m.installedAsset(v2),
                 (QStringList{QStringLiteral("App-2.AppImage"), QStringLiteral("1234"), QStringLiteral("v2")}));

        const OpResult back = m.rollback(v2);
        QVERIFY2(back.ok, qPrintable(back.message));
        QVERIFY(QFile::exists(v1));
        QVERIFY(!QFile::exists(v2));
        QVERIFY(read(m.paths().applications + QStringLiteral("/wrangler-appimage-updatable.desktop")).contains(v1));

        // Rolling back again goes forward to the version we had replaced.
        QVERIFY(m.rollback(v1).ok);
        QVERIFY(QFile::exists(v2));
        QVERIFY(!QFile::exists(v1));
    }

    void movingTheLibraryCarriesLaunchersSettingsAndRollbackAlong()
    {
        QTemporaryDir root;
        AppImageManager m(AppImagePaths::sandbox(root.path()));
        const QString a1 = makeAppImage(m.paths().library, QStringLiteral("App-1.AppImage"), QStringLiteral("Mover"),
                                        QStringLiteral("1"), "one");
        const QString b = makeAppImage(m.paths().library, QStringLiteral("Plain.AppImage"), QStringLiteral("Plain"),
                                       QStringLiteral("1"), "plain");
        QVERIFY(m.addToMenu(a1).ok);
        AppSettings st;
        st.args = QStringLiteral("--stay");
        QVERIFY(m.setSettings(a1, st).ok);
        const QString dl = makeAppImage(m.paths().updateDir(), QStringLiteral("App-2.AppImage.part"),
                                        QStringLiteral("Mover"), QStringLiteral("2"), "two");
        QVERIFY(m.installUpdate(a1, dl, QStringLiteral("App-2.AppImage"), QStringLiteral("App-2.AppImage"), 1,
                                QStringLiteral("v2"))
                    .ok);

        const QString target = root.filePath(QStringLiteral("elsewhere/Apps"));
        const LibraryMovePlan plan = m.planLibraryMove(target);
        QVERIFY2(plan.ok, qPrintable(plan.error));
        QCOMPARE(plan.files.size(), 2);
        QVERIFY(plan.bytes > 0);

        int lastDone = -1;
        const OpResult r = m.changeLibrary(target, true, [&](int done, int total, const QString &) {
            QCOMPARE(total, 2);
            lastDone = done;
        });
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(lastDone, 2);
        QVERIFY(QFile::exists(target + QStringLiteral("/App-2.AppImage")));
        QVERIFY(QFile::exists(target + QStringLiteral("/Plain.AppImage")));
        QVERIFY(QFileInfo(target + QStringLiteral("/Plain.AppImage")).isExecutable());
        QVERIFY(!QFile::exists(m.paths().library + QStringLiteral("/Plain.AppImage")));

        // The saved choice takes effect for a fresh start, and nothing is left to scan in the old folder.
        AppImagePaths after = AppImagePaths::sandbox(root.path());
        after.applyConfig();
        QCOMPARE(after.library, target);
        QCOMPARE(after.scanFolders.first(), target);
        QVERIFY(!after.scanFolders.contains(m.paths().library));
        AppImageManager n(after);

        // Menu entry follows the file and keeps its options.
        const QString v2 = target + QStringLiteral("/App-2.AppImage");
        QVERIFY(n.state(v2).inMenu);
        const QString launcher = read(after.applications + QStringLiteral("/wrangler-appimage-mover.desktop"));
        QVERIFY(launcher.contains(v2));
        QVERIFY(launcher.contains(QStringLiteral("--stay")));
        // The kept previous version came along, and rolling back still works from the new place.
        QVERIFY(n.previousVersion(v2).startsWith(target));
        QVERIFY2(n.rollback(v2).ok, "rollback after moving the library");
        QVERIFY(QFile::exists(target + QStringLiteral("/App-1.AppImage")));
    }

    void decliningTheMoveLeavesFilesAndKeepsScanningTheOldFolder()
    {
        QTemporaryDir root;
        AppImageManager m(AppImagePaths::sandbox(root.path()));
        const QString a = makeAppImage(m.paths().library, QStringLiteral("Stay.AppImage"), QStringLiteral("Stay"),
                                       QStringLiteral("1"), "stay");
        QVERIFY(m.addToMenu(a).ok);
        const QString target = root.filePath(QStringLiteral("NewLib"));
        const OpResult r = m.changeLibrary(target, false);
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(QFile::exists(a));
        QVERIFY(QDir(target).exists());
        QVERIFY(read(m.paths().applications + QStringLiteral("/wrangler-appimage-stay.desktop")).contains(a));

        AppImagePaths after = AppImagePaths::sandbox(root.path());
        after.applyConfig();
        QCOMPARE(after.library, target);
        QVERIFY(after.scanFolders.contains(m.paths().library)); // still found, so it can be moved later
        QCOMPARE(after.scanFolders.first(), target);
    }

    void libraryChoiceIsCheckedBeforeAnythingMoves()
    {
        QTemporaryDir root;
        AppImageManager m(AppImagePaths::sandbox(root.path()));
        QVERIFY(!m.planLibraryMove(QString()).ok);
        QVERIFY(!m.planLibraryMove(QStringLiteral("relative/dir")).ok);
        QVERIFY(!m.planLibraryMove(m.paths().library).ok);                              // already the library
        QVERIFY(!m.planLibraryMove(m.paths().previousDir() + QStringLiteral("/x")).ok); // inside our own workspace
        QFile f(root.filePath(QStringLiteral("afile")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QVERIFY(!m.planLibraryMove(f.fileName()).ok); // a file
        QVERIFY(!m.changeLibrary(QStringLiteral("relative"), true).ok);
        // A refused change saves nothing.
        AppImagePaths after = AppImagePaths::sandbox(root.path());
        after.applyConfig();
        QCOMPARE(after.library, AppImagePaths::sandbox(root.path()).library);
    }

    void nameClashesInTheNewFolderAreRenamedNotOverwritten()
    {
        QTemporaryDir root;
        AppImageManager m(AppImagePaths::sandbox(root.path()));
        const QString mine = makeAppImage(m.paths().library, QStringLiteral("Same.AppImage"), QStringLiteral("Mine"),
                                          QStringLiteral("1"), "mine");
        const QString target = root.filePath(QStringLiteral("Target"));
        const QString theirs = makeAppImage(target, QStringLiteral("Same.AppImage"), QStringLiteral("Theirs"),
                                            QStringLiteral("1"), "theirs");
        const QByteArray theirsBytes = [&] {
            QFile f(theirs);
            f.open(QIODevice::ReadOnly);
            return f.readAll();
        }();
        const LibraryMovePlan plan = m.planLibraryMove(target);
        QCOMPARE(plan.clashes, QStringList{QStringLiteral("Same.AppImage")});
        QVERIFY(m.changeLibrary(target, true).ok);
        QFile f(theirs);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), theirsBytes); // untouched
        QVERIFY(!QFile::exists(mine));
        QCOMPARE(QDir(target).entryList({QStringLiteral("*.AppImage")}, QDir::Files).size(), 2);
    }

    void aFailedUpdateKeepsTheVersionYouCouldRollBackTo()
    {
        if (geteuid() == 0) {
            QSKIP("root ignores the read-only folder this test relies on");
        }
        AppImageManager m(AppImagePaths::sandbox(m_root.path() + QStringLiteral("/failupd")));
        const QString v1 = makeAppImage(m.paths().library, QStringLiteral("Keep-1.AppImage"), QStringLiteral("Keep"),
                                        QStringLiteral("1"), "one");
        const QString d2 = makeAppImage(m.paths().updateDir(), QStringLiteral("Keep-2.part"), QStringLiteral("Keep"),
                                        QStringLiteral("2"), "two");
        QVERIFY(
            m.installUpdate(v1, d2, QStringLiteral("Keep-2.AppImage"), QStringLiteral("a"), 1, QStringLiteral("2")).ok);
        const QString v2 = m.paths().library + QStringLiteral("/Keep-2.AppImage");
        const QString prev = m.previousVersion(v2);
        QVERIFY(!prev.isEmpty());

        // The library cannot be written: the next update must fail without touching what is there.
        const QString d3 = makeAppImage(m.paths().updateDir(), QStringLiteral("Keep-3.part"), QStringLiteral("Keep"),
                                        QStringLiteral("3"), "three");
        const QFile::Permissions was = QFile::permissions(m.paths().library);
        QVERIFY(QFile::setPermissions(m.paths().library, QFile::ReadOwner | QFile::ExeOwner));
        const OpResult r =
            m.installUpdate(v2, d3, QStringLiteral("Keep-3.AppImage"), QStringLiteral("b"), 1, QStringLiteral("3"));
        QFile::setPermissions(m.paths().library, was);
        QVERIFY(!r.ok);
        QVERIFY(QFile::exists(v2));
        QCOMPARE(m.previousVersion(v2), prev); // the copy to roll back to is still there
        QVERIFY(QFile::exists(prev));
    }

    void aBadDownloadChangesNothing()
    {
        AppImageManager m(paths());
        const QString v1 = makeAppImage(m.paths().library, QStringLiteral("Safe.AppImage"), QStringLiteral("Safe"),
                                        QStringLiteral("1"), "one");
        const QString junk = m.paths().updateDir() + QStringLiteral("/Safe-2.part");
        QDir().mkpath(m.paths().updateDir());
        QFile f(junk);
        f.open(QIODevice::WriteOnly);
        f.write("<html>rate limited</html>");
        f.close();
        const OpResult r =
            m.installUpdate(v1, junk, QStringLiteral("Safe-2.AppImage"), QStringLiteral("x"), 1, QStringLiteral("t"));
        QVERIFY(!r.ok);
        QVERIFY(QFile::exists(v1));
        QVERIFY(m.previousVersion(v1).isEmpty());
    }
};

QTEST_GUILESS_MAIN(AppImageManagerTest)
#include "tst_appimagemanager.moc"

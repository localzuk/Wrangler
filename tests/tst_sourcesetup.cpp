// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceSetup.h"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include <atomic>

using namespace Wrangler;

// A machine with nothing set up, answered by a fake probe. Jobs run in dry-run mode, so nothing is installed.
class SourceSetupTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;

    static Alpm::Plan planOf(const QStringList &targets)
    {
        Alpm::Plan p;
        p.ok = true;
        for (const QString &t : targets) {
            Alpm::PackageChange c;
            c.name = t;
            p.install.append(c);
        }
        p.systemUpgrade = true;
        Alpm::PackageChange up;
        up.name = QStringLiteral("glibc");
        p.upgrade.append(up);
        return p;
    }

    SourceSetup::Probe bare() const
    {
        SourceSetup::Probe p;
        p.hasExecutable = [](const QString &) { return false; };
        p.pathExists = [](const QString &) { return false; };
        p.flathubConfigured = [] { return false; };
        p.packageInstalled = [](const QString &) { return false; };
        p.inRepo = [](const QString &n) { return n != QLatin1String("snapd"); };
        p.plan = planOf;
        p.aurHelper = [] { return QString(); };
        p.multilibEnabled = [] { return false; };
        return p;
    }

    static QVariantMap find(const QVariantList &l, const QString &id)
    {
        for (const QVariant &v : l) {
            if (v.toMap().value(QStringLiteral("id")).toString() == id) {
                return v.toMap();
            }
        }
        return {};
    }

  private Q_SLOTS:
    void bareMachineOffersEverythingExceptSnapd()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("a.ini")));
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        const QVariantList l = s.sources();
        QCOMPARE(find(l, QStringLiteral("flatpak")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("available"));
        QVERIFY(find(l, QStringLiteral("flatpak")).value(QStringLiteral("canEnable")).toBool());
        QCOMPARE(find(l, QStringLiteral("aur")).value(QStringLiteral("state")).toString(), QStringLiteral("available"));
        QCOMPARE(find(l, QStringLiteral("appimage")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("available"));
        // snapd is not in the repositories, and there is no AUR helper to build it with.
        QCOMPARE(find(l, QStringLiteral("snap")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("needsAurSetup"));
    }

    void multilibIsUncommentedAndNothingElse()
    {
        const QString conf = QStringLiteral(
            "[extra]\nInclude = /etc/pacman.d/mirrorlist\n\n#[multilib-testing]\n#Include = "
            "/etc/pacman.d/mirrorlist\n\n"
            "#[multilib]\n#Include = /etc/pacman.d/mirrorlist\n\n#[custom]\n#SigLevel = Optional TrustAll\n");
        bool already = true, changed = false;
        const QString out = Alpm::enableMultilibText(conf, &already, &changed);
        QVERIFY(!already);
        QVERIFY(changed);
        QVERIFY(out.contains(QStringLiteral("\n[multilib]\nInclude = /etc/pacman.d/mirrorlist\n")));
        QVERIFY(out.contains(QStringLiteral("#[multilib-testing]\n#Include")));
        QVERIFY(out.contains(QStringLiteral("#[custom]\n#SigLevel")));
        QCOMPARE(out.count(QStringLiteral("Include = /etc/pacman.d/mirrorlist")),
                 3); // extra, multilib, and the commented testing one
        QCOMPARE(out.split(QLatin1Char('\n')).size(), conf.split(QLatin1Char('\n')).size()); // no lines gained or lost

        // Already on: untouched.
        bool a2 = false, c2 = true;
        QCOMPARE(Alpm::enableMultilibText(out, &a2, &c2), out);
        QVERIFY(a2);
        QVERIFY(!c2);
        // Absent: untouched, and says so.
        bool a3 = true, c3 = true;
        QCOMPARE(Alpm::enableMultilibText(QStringLiteral("[core]\nInclude = x\n"), &a3, &c3),
                 QStringLiteral("[core]\nInclude = x\n"));
        QVERIFY(!a3 && !c3);
    }

    void steamNeedsMultilibWhenItIsSwitchedOff()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("g.ini")));
        SourceSetup::Probe pr = bare();
        pr.inRepo = [](const QString &n) { return n == QLatin1String("lutris"); }; // steam lives in multilib
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        const QVariantList l = s.sources();
        QCOMPARE(find(l, QStringLiteral("steam")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("needsMultilib"));
        QCOMPARE(find(l, QStringLiteral("steam")).value(QStringLiteral("action")).toString(),
                 QStringLiteral("setup:multilib"));
        QCOMPARE(find(l, QStringLiteral("lutris")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("available"));
        QCOMPARE(find(l, QStringLiteral("lutris")).value(QStringLiteral("group")).toString(),
                 QStringLiteral("launchers"));

        // The multilib card is the way forward: switch it on, then fetch the package lists.
        const QVariantMap p = s.preview(QStringLiteral("multilib"));
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        const QVariantList steps = p.value(QStringLiteral("steps")).toList();
        QCOMPARE(steps.size(), 2);
        QVERIFY(steps.at(0).toMap().value(QStringLiteral("detail")).toString().contains(QLatin1String("wrangler-bak")));
        QCOMPARE(steps.at(1).toMap().value(QStringLiteral("commands")).toStringList(),
                 QStringList{QStringLiteral("pacman -Sy")});
    }

    // The page asks on a worker thread (the probes run pacman-conf and flatpak); the same answers arrive by signal.
    void sourcesAndPreviewsAreWorkedOutOffTheUiThread()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("async.ini")));
        SourceSetup::Probe pr = bare();
        QThread *ui = QThread::currentThread();
        std::atomic<bool> probedOnUi = false;
        pr.inRepo = [ui, &probedOnUi](const QString &n) {
            probedOnUi = probedOnUi || QThread::currentThread() == ui;
            return n == QLatin1String("lutris");
        };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        QSignalSpy loaded(&s, &SourceSetup::sourcesLoaded);
        s.loadSources();
        QCOMPARE(loaded.count(), 0);
        QVERIFY(loaded.wait(5000));
        QVERIFY(!probedOnUi);
        const QVariantList l = loaded.first().at(0).toList();
        QCOMPARE(find(l, QStringLiteral("steam")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("needsMultilib"));

        QSignalSpy previewed(&s, &SourceSetup::previewLoaded);
        s.loadPreview(QStringLiteral("multilib"));
        QVERIFY(previewed.wait(5000));
        QCOMPARE(previewed.first().at(0).toString(), QStringLiteral("multilib"));
        const QVariantMap p = previewed.first().at(1).toMap();
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        QCOMPARE(p.value(QStringLiteral("steps")).toList().size(), 2);
    }

    void steamInstallsDirectlyOnceMultilibIsOn()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("h.ini")));
        SourceSetup::Probe pr = bare();
        pr.multilibEnabled = [] { return true; };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        const QVariantList l = s.sources();
        QCOMPARE(find(l, QStringLiteral("steam")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("available"));
        QVERIFY(find(l, QStringLiteral("multilib")).isEmpty()); // no card once it is on
        const QVariantMap p = s.preview(QStringLiteral("steam"));
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        QVERIFY(p.value(QStringLiteral("packages")).toStringList().contains(QStringLiteral("steam")));
    }

    void heroicComesFromTheAurWhenTheRepositoriesLackIt()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("i.ini")));
        SourceSetup::Probe pr = bare();
        pr.aurHelper = [] { return QStringLiteral("paru"); };
        pr.inRepo = [](const QString &n) { return !n.startsWith(QLatin1String("heroic")); };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        const QVariantMap h = find(s.sources(), QStringLiteral("heroic"));
        QCOMPARE(h.value(QStringLiteral("state")).toString(), QStringLiteral("needsAur"));
        QCOMPARE(h.value(QStringLiteral("action")).toString(), QStringLiteral("aur:heroic-games-launcher-bin"));
        QVERIFY(!h.value(QStringLiteral("canEnable")).toBool());
    }

    void flatpakPreviewListsInstallThenFlathub()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("b.ini")));
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        const QVariantMap p = s.preview(QStringLiteral("flatpak"));
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        const QVariantList steps = p.value(QStringLiteral("steps")).toList();
        QCOMPARE(steps.size(), 2);
        QVERIFY(steps.at(0).toMap().value(QStringLiteral("title")).toString().contains(QLatin1String("flatpak")));
        QVERIFY(steps.at(1)
                    .toMap()
                    .value(QStringLiteral("commands"))
                    .toStringList()
                    .first()
                    .contains(QLatin1String("flathub")));
        QVERIFY(p.value(QStringLiteral("systemUpgrade")).toBool());
        QVERIFY(!p.value(QStringLiteral("notes")).toStringList().isEmpty());
    }

    void readySourcesHaveNothingToDo()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("c.ini")));
        SourceSetup::Probe pr = bare();
        pr.hasExecutable = [](const QString &) { return true; };
        pr.flathubConfigured = [] { return true; };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        QCOMPARE(find(s.sources(), QStringLiteral("flatpak")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("ready"));
        QCOMPARE(s.enable(QStringLiteral("flatpak")), 0);
    }

    void snapdInstalledNeedsOnlyTheService()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("d.ini")));
        SourceSetup::Probe pr = bare();
        pr.hasExecutable = [](const QString &n) { return n == QLatin1String("snap"); };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        const QVariantMap p = s.preview(QStringLiteral("snap"));
        QVERIFY(p.value(QStringLiteral("ok")).toBool());
        QCOMPARE(p.value(QStringLiteral("steps")).toList().size(), 1);
        QVERIFY(p.value(QStringLiteral("packages")).toStringList().isEmpty());
    }

    void enablingRunsEveryStepAndTurnsTheSourceOn()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("e.ini")));
        prefs.setEnabledSources({QStringLiteral("Native")});
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        QSignalSpy done(&s, &SourceSetup::setupFinished);
        const int id = s.enable(QStringLiteral("flatpak"));
        QVERIFY(id > 0);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QVERIFY(done.first().at(1).toBool());
        QCOMPARE(queue.stateOf(id), JobQueue::Succeeded);
        const QString log = queue.logOf(id).join(QLatin1Char('\n'));
        QVERIFY(log.contains(QLatin1String("Step 1 of 2")));
        QVERIFY(log.contains(QLatin1String("Step 2 of 2")));
        QVERIFY(prefs.enabledSources().contains(QStringLiteral("Flatpak")));
    }

    // ---- the launchers beyond Steam, Lutris and Heroic

    void prismComesFromTheRepositoriesWhenTheyHaveIt()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p1.ini")));
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        const QVariantMap prism = find(s.sources(), QStringLiteral("prism"));
        QCOMPARE(prism.value(QStringLiteral("state")).toString(), QStringLiteral("available"));
        QCOMPARE(prism.value(QStringLiteral("group")).toString(), QStringLiteral("launchers"));
        QVERIFY(prism.value(QStringLiteral("canEnable")).toBool());
        const QVariantMap plan = s.preview(QStringLiteral("prism"));
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        QVERIFY(plan.value(QStringLiteral("commands")).toStringList().first().contains(QLatin1String("prismlauncher")));
    }

    void flatpakOnlyLaunchersNeedFlathubFirst()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p2.ini")));
        SourceSetup::Probe pr = bare();
        pr.inRepo = [](const QString &) { return false; };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        for (const char *id : {"bottles", "itch", "prism"}) {
            const QVariantMap l = find(s.sources(), QString::fromLatin1(id));
            QCOMPARE(l.value(QStringLiteral("state")).toString(), QStringLiteral("needsFlatpak"));
            QCOMPARE(l.value(QStringLiteral("action")).toString(), QStringLiteral("setup:flatpak"));
            QVERIFY(!l.value(QStringLiteral("canEnable")).toBool());
        }
    }

    void withFlathubTheyInstallAsFlatpaksAndTheCommandIsShown()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p3.ini")));
        SourceSetup::Probe pr = bare();
        pr.inRepo = [](const QString &) { return false; };
        pr.hasExecutable = [](const QString &n) { return n == QLatin1String("flatpak"); };
        pr.flathubConfigured = [] { return true; };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        const QVariantMap plan = s.preview(QStringLiteral("bottles"));
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        QCOMPARE(plan.value(QStringLiteral("commands")).toStringList(),
                 QStringList{QStringLiteral("flatpak install -y flathub com.usebottles.bottles")});
        QSignalSpy done(&s, &SourceSetup::setupFinished);
        const int id = s.enable(QStringLiteral("itch"));
        QVERIFY(id > 0);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QVERIFY(queue.logOf(id).join(QLatin1Char('\n')).contains(QLatin1String("io.itch.itch")));
    }

    void anInstalledLauncherIsReadyWhetherNativeFlatpakOrAppImage()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p4.ini")));
        SourceSetup::Probe pr = bare();
        pr.hasExecutable = [](const QString &n) { return n == QLatin1String("prismlauncher"); };
        pr.pathExists = [](const QString &path) {
            return path.endsWith(QLatin1String("/.var/app/com.usebottles.bottles"));
        };
        pr.hasFile = [](const QString &d, const QStringList &) { return d.endsWith(QLatin1String("/Applications")); };
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, pr);
        s.setHome(QStringLiteral("/home/someone"));
        AppImagePaths paths = AppImagePaths::sandbox(dir.path());
        s.setAppImagePaths(paths);
        const QVariantList l = s.sources();
        for (const char *id : {"prism", "bottles", "curseforge"}) {
            QCOMPARE(find(l, QString::fromLatin1(id)).value(QStringLiteral("state")).toString(),
                     QStringLiteral("ready"));
        }
        QCOMPARE(find(l, QStringLiteral("itch")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("needsFlatpak"));
    }

    void curseForgeIsTheOfficialAppImageAfterFuse2()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p5.ini")));
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        s.setAppImagePaths(AppImagePaths::sandbox(dir.filePath(QStringLiteral("cf"))));
        const QVariantMap plan = s.preview(QStringLiteral("curseforge"));
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        const QVariantList steps = plan.value(QStringLiteral("steps")).toList();
        QCOMPARE(steps.size(), 2); // fuse2 is missing on a bare machine, so it comes first
        QVERIFY(steps.at(0).toMap().value(QStringLiteral("title")).toString().contains(QLatin1String("fuse2")));
        QCOMPARE(steps.at(1).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Download CurseForge"));
        const QString all = plan.value(QStringLiteral("commands")).toStringList().join(QLatin1Char('\n'));
        QVERIFY(all.contains(QLatin1String("curseforge.overwolf.com/downloads/curseforge-latest-linux.AppImage")));
        QVERIFY(plan.value(QStringLiteral("notes"))
                    .toStringList()
                    .join(QLatin1Char(' '))
                    .contains(QLatin1String("Ubuntu")));
        QSignalSpy done(&s, &SourceSetup::setupFinished);
        const int id = s.enable(QStringLiteral("curseforge"));
        QVERIFY(id > 0);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QVERIFY(done.first().at(1).toBool());
        QVERIFY(queue.logOf(id).join(QLatin1Char('\n')).contains(QLatin1String("chmod +x")));
    }

    void curseForgeDownloadsIntoTheLibraryAndMustBeAnAppImage()
    {
        // A real download against a local server: what is not an AppImage never reaches the library.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray body = QByteArray("not an appimage");
        connect(&server, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *c = server.nextPendingConnection()) {
                connect(c, &QTcpSocket::readyRead, c, [c, &body] {
                    c->readAll();
                    c->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                             "\r\nConnection: close\r\n\r\n" + body);
                    c->disconnectFromHost();
                });
            }
        });
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("p6.ini")));
        SourceSetup::Probe pr = bare();
        pr.pathExists = [](const QString &path) {
            return path.contains(QLatin1String("libfuse.so.2"));
        }; // FUSE 2 is there
        SourceSetup s(&queue, Executors(Executors::Direct), &prefs, pr);
        const AppImagePaths paths = AppImagePaths::sandbox(dir.filePath(QStringLiteral("cf2")));
        s.setAppImagePaths(paths);
        s.setCurseForgeUrl(QStringLiteral("http://127.0.0.1:%1/CurseForge.AppImage").arg(server.serverPort()));
        QSignalSpy done(&s, &SourceSetup::setupFinished);
        const int id = s.enable(QStringLiteral("curseforge"));
        QVERIFY(id > 0);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QVERIFY(!done.first().at(1).toBool());
        QVERIFY(queue.logOf(id).join(QLatin1Char('\n')).contains(QLatin1String("not an AppImage")));
        QVERIFY(QDir(paths.library).entryList({QStringLiteral("*.AppImage")}, QDir::Files).isEmpty());
    }

    void aurSetupTurnsTheAurOn()
    {
        JobQueue queue;
        Preferences prefs(dir.filePath(QStringLiteral("f.ini")));
        prefs.setIncludeAur(false);
        SourceSetup s(&queue, Executors(Executors::DryRun), &prefs, bare());
        QSignalSpy done(&s, &SourceSetup::setupFinished);
        QVERIFY(s.enable(QStringLiteral("aur")) > 0);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QVERIFY(prefs.includeAur());
    }
};

QTEST_MAIN(SourceSetupTest)
#include "tst_sourcesetup.moc"

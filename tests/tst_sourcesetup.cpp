// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceSetup.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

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

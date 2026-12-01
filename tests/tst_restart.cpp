// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "updates/RestartMonitor.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using Wrangler::RestartMonitor;

class TestRestart : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    RestartMonitor::Paths paths() const
    {
        RestartMonitor::Paths p;
        p.stateFile = m_dir.filePath(QStringLiteral("state/restart.json"));
        p.bootIdFile = m_dir.filePath(QStringLiteral("boot_id"));
        p.modulesDir = m_dir.filePath(QStringLiteral("modules"));
        p.kernelRelease = QStringLiteral("6.12.1-arch1-1");
        return p;
    }
    void setBoot(const QByteArray &id)
    {
        QFile f(m_dir.filePath(QStringLiteral("boot_id")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(id + '\n');
    }

  private Q_SLOTS:
    void init()
    {
        QDir(m_dir.path()).removeRecursively();
        QDir().mkpath(m_dir.filePath(QStringLiteral("modules/6.12.1-arch1-1")));
        setBoot("boot-a");
    }

    void nothingToSay()
    {
        RestartMonitor m(paths());
        QVERIFY(!m.needed());
    }

    void markedUntilTheNextBoot()
    {
        {
            RestartMonitor m(paths());
            QSignalSpy spy(&m, &RestartMonitor::changed);
            m.markNeeded();
            QVERIFY(m.needed());
            QCOMPARE(spy.count(), 1);
        }
        QVERIFY(RestartMonitor(paths()).needed()); // Wrangler reopened, same boot
        setBoot("boot-b");
        QVERIFY(!RestartMonitor(paths()).needed()); // restarted
        QVERIFY(!QFile::exists(paths().stateFile));
    }

    void newKernelInstalledByAnyone()
    {
        RestartMonitor m(paths());
        QSignalSpy spy(&m, &RestartMonitor::changed);
        QDir(m_dir.filePath(QStringLiteral("modules/6.12.1-arch1-1"))).removeRecursively();
        QDir().mkpath(m_dir.filePath(QStringLiteral("modules/6.12.2-arch1-1")));
        m.recheck();
        QVERIFY(m.needed());
        QCOMPARE(spy.count(), 1);
        QVERIFY(m.reason().contains(QStringLiteral("kernel")));
    }

    void noModulesFolderSaysNothing()
    {
        QDir(m_dir.filePath(QStringLiteral("modules"))).removeRecursively();
        QVERIFY(!RestartMonitor(paths()).needed());
    }

    void dismissedForThisBootOnly()
    {
        {
            RestartMonitor m(paths());
            m.markNeeded();
            QSignalSpy spy(&m, &RestartMonitor::changed);
            m.dismiss();
            QVERIFY(!m.needed());
            QVERIFY(m.pending());
            QCOMPARE(spy.count(), 1);
        }
        RestartMonitor again(paths());
        QVERIFY(!again.needed()); // not brought back by reopening Wrangler
        again.markNeeded();       // but a new update that needs a restart reminds again
        QVERIFY(again.needed());
    }
};

QTEST_GUILESS_MAIN(TestRestart)
#include "tst_restart.moc"

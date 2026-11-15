// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "history/HistoryEntry.h"

#include <QFile>
#include <QtTest>

using namespace Wrangler;

class HistoryTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void parsesEveryKindOfPacmanLogLine()
    {
        const QByteArray log = "[2026-11-14T21:30:01+0100] [PACMAN] Running 'pacman -Syu'\n"
                               "[2026-11-14T21:30:02+0100] [ALPM] transaction started\n"
                               "[2026-11-14T21:30:03+0100] [ALPM] upgraded linux-cachyos (6.12.1-1 -> 6.12.2-1)\n"
                               "[2026-11-14T21:30:04+0100] [ALPM] installed newlib (1.0-1)\n"
                               "[2026-11-14T21:30:05+0100] [ALPM] removed oldlib (2.3-4)\n"
                               "[2026-11-14T21:30:06+0100] [ALPM] downgraded thing (2.0-1 -> 1.9-1)\n"
                               "[2026-11-14T21:30:07+0100] [ALPM] reinstalled again (1.0-1)\n"
                               "[2026-11-14T21:30:08+0100] [ALPM] running 'texinfo-install.hook'...\n"
                               "[2026-11-14T21:30:09+0100] [ALPM-SCRIPTLET] some script output\n"
                               "garbage line\n";
        const QList<HistoryEntry> e = parsePacmanLog(log);
        QCOMPARE(e.size(), 5);
        QCOMPARE(e.at(0).action, QStringLiteral("upgrade"));
        QCOMPARE(e.at(0).name, QStringLiteral("linux-cachyos"));
        QCOMPARE(e.at(0).from, QStringLiteral("6.12.1-1"));
        QCOMPARE(e.at(0).to, QStringLiteral("6.12.2-1"));
        QCOMPARE(e.at(1).action, QStringLiteral("install"));
        QCOMPARE(e.at(1).to, QStringLiteral("1.0-1"));
        QCOMPARE(e.at(2).action, QStringLiteral("remove"));
        QCOMPARE(e.at(2).from, QStringLiteral("2.3-4"));
        QCOMPARE(e.at(3).action, QStringLiteral("downgrade"));
        QCOMPARE(e.at(4).action, QStringLiteral("reinstall"));
        for (const HistoryEntry &x : e) {
            QCOMPARE(x.source, Source::Native);
        }
        // The timestamp keeps its offset: 21:30 at +01:00 is 20:30 UTC.
        QCOMPARE(e.at(0).time.toUTC().time().hour(), 20);
        QCOMPARE(e.at(0).time.toUTC().date(), QDate(2026, 11, 14));
    }

    void parsesFlatpakHistoryInSeveralTimeFormats()
    {
        const QString text =
            QStringLiteral("2026-11-10 09:15:00\\tinstall\\tapp/org.kde.krita/x86_64/stable\\tflathub\\tsystem\\n"
                           "2026-11-11 10:00:00\\tupdate\\truntime/org.kde.Platform/x86_64/6.8\\tflathub\\tsystem\\n"
                           "2026-11-12 10:00:00\\tuninstall\\tapp/org.old.App/x86_64/stable\\tflathub\\tuser\\n"
                           "Nov 13 11:22:33\\tdeploy\\tapp/org.x.Y/x86_64/stable\\tflathub\\tsystem\\n"
                           "not a history line\\n"
                           "unparseable time\\tinstall\\tapp/a.b.C/x86_64/stable\\n")
                .replace(QStringLiteral("\\t"), QStringLiteral("\t"))
                .replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        const QList<HistoryEntry> e = parseFlatpakHistory(text);
        QCOMPARE(e.size(), 4);
        QCOMPARE(e.at(0).action, QStringLiteral("install"));
        QCOMPARE(e.at(0).name, QStringLiteral("org.kde.krita"));
        QCOMPARE(e.at(0).to, QStringLiteral("stable"));
        QCOMPARE(e.at(0).detail, QStringLiteral("flathub, system"));
        QCOMPARE(e.at(1).action, QStringLiteral("upgrade"));
        QCOMPARE(e.at(1).name, QStringLiteral("org.kde.Platform"));
        QCOMPARE(e.at(2).action, QStringLiteral("remove"));
        QCOMPARE(e.at(3).action, QStringLiteral("other"));
        QVERIFY(e.at(3).time.isValid());
        QVERIFY(e.at(3).time <= QDateTime::currentDateTime().addDays(1)); // a year-less date is never in the future
        for (const HistoryEntry &x : e) {
            QCOMPARE(x.source, Source::Flatpak);
        }
    }

    void parsesSnapChangesAndSkipsNoise()
    {
        const QByteArray json =
            "{\"result\":[\n"
            "            "
            "{\"id\":\"1\",\"kind\":\"install-snap\",\"status\":\"Done\",\"spawn-time\":\"2026-11-01T10:00:00Z\","
            "\"ready-time\":\"2026-11-01T10:00:30Z\",\"data\":{\"snap-names\":[\"krita\"]}},\n"
            "            "
            "{\"id\":\"2\",\"kind\":\"refresh-snap\",\"status\":\"Done\",\"spawn-time\":\"2026-11-02T10:00:00Z\","
            "\"ready-time\":\"2026-11-02T10:01:00Z\",\"data\":{\"snap-names\":[\"firefox\",\"core22\"]}},\n"
            "            "
            "{\"id\":\"3\",\"kind\":\"remove-snap\",\"status\":\"Error\",\"spawn-time\":\"2026-11-03T10:00:00Z\","
            "\"data\":{\"snap-names\":[\"broken\"]}},\n"
            "            "
            "{\"id\":\"4\",\"kind\":\"connect-snap\",\"status\":\"Done\",\"spawn-time\":\"2026-11-04T10:00:00Z\","
            "\"data\":{\"snap-names\":[\"x\"]}},\n"
            "            {\"id\":\"5\",\"kind\":\"install-snap\",\"status\":\"Done\",\"data\":{}}]}";
        const QList<HistoryEntry> e = parseSnapChanges(json);
        QCOMPARE(e.size(),
                 4); // krita, firefox, core22 (one change, two snaps), broken; connect and nameless are ignored
        QCOMPARE(e.at(0).name, QStringLiteral("krita"));
        QCOMPARE(e.at(0).action, QStringLiteral("install"));
        QCOMPARE(e.at(1).action, QStringLiteral("upgrade"));
        QCOMPARE(e.at(2).name, QStringLiteral("core22"));
        QCOMPARE(e.at(3).action, QStringLiteral("remove"));
        QVERIFY(e.at(3).detail.contains(QStringLiteral("Error"))); // a failed change is recorded as such
        QVERIFY(parseSnapChanges("not json").isEmpty());
    }

    void mergeIsNewestFirstAcrossSources()
    {
        HistoryEntry a, b, c;
        a.time = QDateTime(QDate(2026, 1, 1), QTime(10, 0), Qt::UTC);
        a.source = Source::Native;
        b.time = QDateTime(QDate(2026, 1, 3), QTime(10, 0), Qt::UTC);
        b.source = Source::Snap;
        c.time = QDateTime(QDate(2026, 1, 2), QTime(10, 0), Qt::UTC);
        c.source = Source::Flatpak;
        const QList<HistoryEntry> m = mergeHistory({{a}, {b}, {c}});
        QCOMPARE(m.at(0).source, Source::Snap);
        QCOMPARE(m.at(1).source, Source::Flatpak);
        QCOMPARE(m.at(2).source, Source::Native);
    }

    // This machine's own pacman.log: read-only, and a sanity check that the parser copes with 20k real lines.
    void readsThisMachinesPacmanLog()
    {
        if (!QFile::exists(QStringLiteral("/var/log/pacman.log"))) {
            QSKIP("no pacman.log");
        }
        const QList<HistoryEntry> e = readPacmanLog(QStringLiteral("/var/log/pacman.log"), 100000);
        QVERIFY(e.size() > 100);
        int upgrades = 0;
        for (const HistoryEntry &x : e) {
            QVERIFY(x.time.isValid() && !x.name.isEmpty());
            if (x.action == QLatin1String("upgrade")) {
                ++upgrades;
                QVERIFY2(!x.from.isEmpty() && !x.to.isEmpty(), qPrintable(x.name));
            }
        }
        QVERIFY(upgrades > 0);
        qInfo("parsed %d package events from the real pacman.log (%d upgrades)", int(e.size()), upgrades);
        QCOMPARE(readPacmanLog(QStringLiteral("/nonexistent/pacman.log")).size(), 0);
    }
};

QTEST_GUILESS_MAIN(HistoryTest)
#include "tst_history.moc"

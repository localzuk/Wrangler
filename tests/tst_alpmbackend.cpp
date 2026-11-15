// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/alpm/AlpmBackend.h"

#include <QDir>
#include <QSet>
#include <QtTest>

using namespace Wrangler;

// Reads the real local pacman database; skipped on machines without one.
class AlpmBackendTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void readsLocalDatabase()
    {
        if (!QDir(QStringLiteral("/var/lib/pacman/local")).exists()) {
            QSKIP("no pacman database on this machine");
        }
        AlpmBackend backend(QStringLiteral("/"), QStringLiteral("/var/lib/pacman"), QString());
        const Inventory inv = backend.readInventory();
        QVERIFY(inv.items.size() > 50);

        QSet<QString> names;
        int explicitCount = 0;
        for (const Item &i : inv.items) {
            names.insert(i.ref.id);
            explicitCount += i.explicitlyInstalled;
            QVERIFY(!i.version.isEmpty());
        }
        QCOMPARE(names.size(), int(inv.items.size())); // unique
        QVERIFY(explicitCount > 0 && explicitCount < inv.items.size());

        QVERIFY(!inv.edges.isEmpty());
        for (const Edge &e : inv.edges) {
            QVERIFY2(names.contains(e.from.id) && names.contains(e.to.id),
                     qPrintable(e.from.id + QLatin1String("->") + e.to.id));
            QVERIFY(e.from.id != e.to.id);
        }
        // Files come from the local files db.
        QVERIFY(!backend.files(inv.items.first()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(AlpmBackendTest)
#include "tst_alpmbackend.moc"

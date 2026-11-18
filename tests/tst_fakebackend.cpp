// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"

#include <QSet>
#include <QtTest>

using namespace Wrangler;

class FakeBackendTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void inventoryCoversAllSources()
    {
        FakeBackend backend;
        const Inventory inv = backend.loadInstalled().result();
        QVERIFY(!inv.items.isEmpty());
        QSet<Source> sources;
        for (const Item &i : inv.items) {
            sources.insert(i.ref.source);
        }
        QCOMPARE(sources.size(), 6); // pacman, AUR, Flatpak, Snap, AppImage and the game launchers
    }

    void refsAreUnique()
    {
        const Inventory inv = FakeBackend::fixture();
        QSet<ItemRef> refs;
        for (const Item &i : inv.items) {
            QVERIFY2(!refs.contains(i.ref), qPrintable(i.ref.id));
            refs.insert(i.ref);
        }
    }

    void edgesReferenceKnownItems()
    {
        const Inventory inv = FakeBackend::fixture();
        QSet<ItemRef> refs;
        for (const Item &i : inv.items) {
            refs.insert(i.ref);
        }
        QVERIFY(!inv.edges.isEmpty());
        for (const Edge &e : inv.edges) {
            QVERIFY2(refs.contains(e.from), qPrintable(e.from.id));
            QVERIFY2(refs.contains(e.to), qPrintable(e.to.id));
        }
    }

    void firefoxIsInstalledTwice()
    {
        const Inventory inv = FakeBackend::fixture();
        int n = 0;
        for (const Item &i : inv.items) {
            n += i.name == QLatin1String("firefox");
        }
        QCOMPARE(n, 2);
    }
};

QTEST_GUILESS_MAIN(FakeBackendTest)
#include "tst_fakebackend.moc"

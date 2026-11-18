// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"
#include "model/InventoryFilterModel.h"
#include "model/ItemListModel.h"

#include <QSignalSpy>
#include <QtTest>

using namespace Wrangler;

class FilterModelTest : public QObject
{
    Q_OBJECT
    FakeBackend backend;
    ItemListModel source;
    InventoryFilterModel proxy;

  private Q_SLOTS:
    void initTestCase()
    {
        source.setBackend(&backend);
        proxy.setSourceModel(&source);
        QSignalSpy spy(&source, &ItemListModel::countChanged);
        source.reload();
        QVERIFY(spy.count() > 0 || spy.wait(1000));
    }

    void appsOnlyShowsExplicitItems()
    {
        proxy.setAppsOnly(true);
        for (int r = 0; r < proxy.rowCount(); ++r) {
            QVERIFY(proxy.index(r, 0).data(ItemListModel::ExplicitRole).toBool());
        }
        const int apps = proxy.rowCount();
        proxy.setAppsOnly(false);
        QVERIFY(proxy.rowCount() > apps);
    }

    void searchAndSourceMask()
    {
        proxy.setAppsOnly(false);
        proxy.setSearchText(QStringLiteral("firefox"));
        QCOMPARE(proxy.rowCount(), 2);
        proxy.setSourceMask(1 << int(Source::Snap));
        QCOMPARE(proxy.rowCount(), 1);
        proxy.setSourceMask(0xFFFF);
        proxy.setSearchText({});
    }

    void categoryCountsIgnoreTheCategoryFilter()
    {
        proxy.setAppsOnly(false);
        proxy.setCategory({});
        const QVariantList all = proxy.categories();
        QCOMPARE(all.first().toMap().value(QStringLiteral("count")).toInt(), int(source.count()));
        proxy.setCategory(QStringLiteral("no-such-category"));
        QCOMPARE(proxy.rowCount(), 0);
        QCOMPARE(proxy.categories().first().toMap().value(QStringLiteral("count")).toInt(), int(source.count()));
        proxy.setCategory({});
    }

    void sourceChipCountsMatchWhatChoosingThatSourceShows()
    {
        // The number on a source chip must be the number of rows you get when you pick it, under the same filters.
        for (bool appsOnly : {true, false}) {
            proxy.setAppsOnly(appsOnly);
            proxy.setSourceMask(0xFFFF);
            const QVariantMap counts = proxy.sourceCounts();
            QVERIFY(!counts.isEmpty());
            int total = 0;
            for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
                proxy.setSourceMask(1 << it.key().toInt());
                QCOMPARE(proxy.rowCount(), it.value().toInt());
                total += it.value().toInt();
            }
            proxy.setSourceMask(0xFFFF);
            QCOMPARE(proxy.rowCount(), total);
            // The counts do not shrink when one source is chosen: they say what each chip would show.
            proxy.setSourceMask(1 << counts.cbegin().key().toInt());
            QCOMPARE(proxy.sourceCounts(), counts);
        }
        proxy.setSourceMask(0xFFFF);
        proxy.setAppsOnly(false);
    }

    void runtimesViewShowsOnlyRuntimesWhoeverChoseThem()
    {
        proxy.setAppsOnly(false);
        proxy.setRuntimesOnly(false);
        const int everything = proxy.rowCount();
        proxy.setRuntimesOnly(true);
        QVERIFY(proxy.rowCount() > 0);
        QVERIFY(proxy.rowCount() < everything);
        for (int r = 0; r < proxy.rowCount(); ++r) {
            QCOMPARE(proxy.index(r, 0).data(ItemListModel::KindRole).toInt(), int(Kind::Runtime));
        }
        // It does not matter that "apps only" is also on: this view is its own choice.
        proxy.setAppsOnly(true);
        const int withApps = proxy.rowCount();
        proxy.setAppsOnly(false);
        QCOMPARE(withApps, proxy.rowCount());
        // The chip counts agree with the view.
        int total = 0;
        const QVariantMap counts = proxy.sourceCounts();
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            total += it.value().toInt();
        }
        QCOMPARE(total, proxy.rowCount());
        proxy.setRuntimesOnly(false);
    }

    void sortBySizeDescending()
    {
        proxy.setAppsOnly(false);
        proxy.setSortMode(1);
        qint64 prev = std::numeric_limits<qint64>::max();
        for (int r = 0; r < proxy.rowCount(); ++r) {
            const qint64 s = proxy.index(r, 0).data(ItemListModel::InstalledSizeRole).toLongLong();
            QVERIFY(s <= prev);
            prev = s;
        }
    }
};

QTEST_GUILESS_MAIN(FilterModelTest)
#include "tst_filtermodel.moc"

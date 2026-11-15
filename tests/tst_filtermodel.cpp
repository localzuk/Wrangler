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

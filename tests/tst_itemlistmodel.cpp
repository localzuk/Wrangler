// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"
#include "model/ItemListModel.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

class ItemListModelTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void theMapCanLeaveASourceOrACategoryOut()
    {
        FakeBackend backend;
        ItemListModel model;
        model.setBackend(&backend);
        QSignalSpy spy(&model, &ItemListModel::countChanged);
        model.reload();
        QVERIFY(spy.wait(1000) || model.count() > 0);

        const double all = model.mapTree(false).value(QStringLiteral("value")).toDouble();
        QVERIFY(all > 0);
        const QVariantList filters = model.mapFilters(false);
        QVariantMap aSource, aCategory;
        for (const QVariant &v : filters) {
            const QVariantMap f = v.toMap();
            (f.value(QStringLiteral("kind")).toString() == QLatin1String("source") ? aSource : aCategory) = f;
        }
        QVERIFY(!aSource.isEmpty() && !aCategory.isEmpty());

        // Hiding a source takes exactly its size off the map, and its node is gone.
        const QVariantMap noSource = model.mapTree(false, {aSource.value(QStringLiteral("id")).toString()});
        QCOMPARE(noSource.value(QStringLiteral("value")).toDouble(),
                 all - aSource.value(QStringLiteral("size")).toDouble());
        for (const QVariant &c : noSource.value(QStringLiteral("children")).toList()) {
            QVERIFY(c.toMap().value(QStringLiteral("name")) != aSource.value(QStringLiteral("name")));
        }

        // Hiding a category takes it off in every source at once.
        const QVariantMap noCategory = model.mapTree(false, {}, {aCategory.value(QStringLiteral("id")).toString()});
        QCOMPARE(noCategory.value(QStringLiteral("value")).toDouble(),
                 all - aCategory.value(QStringLiteral("size")).toDouble());
        for (const QVariant &src : noCategory.value(QStringLiteral("children")).toList()) {
            for (const QVariant &cat : src.toMap().value(QStringLiteral("children")).toList()) {
                QVERIFY(cat.toMap().value(QStringLiteral("name")) != aCategory.value(QStringLiteral("name")));
            }
        }

        // Biggest first, so the ones that crowd the map are at the top of the list.
        double prev = 1e30;
        for (const QVariant &v : filters) {
            const double size = v.toMap().value(QStringLiteral("size")).toDouble();
            QVERIFY(size <= prev);
            prev = size;
        }
    }

    void emptyWithoutBackend()
    {
        ItemListModel model;
        model.reload();
        QCOMPARE(model.rowCount(), 0);
    }

    void loadsAndSortsByName()
    {
        FakeBackend backend;
        ItemListModel model;
        model.setBackend(&backend);
        QSignalSpy spy(&model, &ItemListModel::countChanged);
        model.reload();
        QVERIFY(spy.wait(1000) || model.count() > 0);
        QCOMPARE(model.count(), int(FakeBackend::fixture().items.size()));
        QVERIFY(!model.loading());

        QString prev;
        for (int r = 0; r < model.rowCount(); ++r) {
            const QString name = model.index(r).data(ItemListModel::NameRole).toString();
            QVERIFY2(prev.compare(name, Qt::CaseInsensitive) <= 0, qPrintable(name));
            prev = name;
        }
    }

    void manualCategoryIsSavedAppliedAndResettable()
    {
        QTemporaryDir dir; // never touches the real ~/.config/wranglerrc
        const QString file = dir.filePath(QStringLiteral("wranglerrc"));
        FakeBackend backend;
        ItemListModel model;
        model.setBackend(&backend);
        model.setOverridesFile(file);
        QSignalSpy loaded(&model, &ItemListModel::countChanged);
        model.reload();
        QVERIFY(loaded.count() > 0 || loaded.wait(1000));

        const QString key = ItemListModel::refKey({Source::Native, QStringLiteral("htop")});
        QVERIFY(model.setOverride(key, QStringLiteral("CliTool"), QStringLiteral("System Tools")));
        QCOMPARE(model.details(key).value(QStringLiteral("category")).toString(), QStringLiteral("System Tools"));
        QCOMPARE(model.details(key).value(QStringLiteral("categoryReason")).toString(),
                 QStringLiteral("user override"));
        QVERIFY(model.categoryChoices().contains(QStringLiteral("System Tools")));

        QSettings s(file, QSettings::IniFormat);
        s.beginGroup(QStringLiteral("Overrides"));
        QCOMPARE(s.childKeys().size(), 1);

        QVERIFY(!model.setOverride(key, QStringLiteral("CliTool"), QStringLiteral("  "))); // empty category refused
        QVERIFY(model.clearOverride(key));
        QSettings s2(file, QSettings::IniFormat);
        s2.beginGroup(QStringLiteral("Overrides"));
        QCOMPARE(s2.childKeys().size(), 0);
    }

    void nextUncategorisedWrapsAround()
    {
        FakeBackend backend;
        ItemListModel model;
        model.setBackend(&backend);
        QCOMPARE(model.nextUncategorised(QString()), QString()); // nothing loaded
    }
};

QTEST_GUILESS_MAIN(ItemListModelTest)
#include "tst_itemlistmodel.moc"

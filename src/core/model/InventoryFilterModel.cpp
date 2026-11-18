// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/InventoryFilterModel.h"

#include "model/ItemListModel.h"

#include <QMap>

namespace Wrangler
{
InventoryFilterModel::InventoryFilterModel(QObject *parent) : QSortFilterProxyModel(parent)
{
    setSortCaseSensitivity(Qt::CaseInsensitive);
    connect(this, &QAbstractItemModel::rowsInserted, this, &InventoryFilterModel::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &InventoryFilterModel::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &InventoryFilterModel::countChanged);
}

void InventoryFilterModel::setSourceModel(QAbstractItemModel *model)
{
    QSortFilterProxyModel::setSourceModel(model);
    if (model) {
        connect(model, &QAbstractItemModel::modelReset, this, &InventoryFilterModel::categoriesChanged);
        connect(model, &QAbstractItemModel::dataChanged, this, &InventoryFilterModel::categoriesChanged);
    }
    sort(0);
}

void InventoryFilterModel::refilter()
{
    invalidateFilter();
    Q_EMIT categoriesChanged();
    Q_EMIT countChanged();
}

void InventoryFilterModel::setAppsOnly(bool v)
{
    if (m_appsOnly != v) {
        m_appsOnly = v;
        Q_EMIT appsOnlyChanged();
        refilter();
    }
}

void InventoryFilterModel::setSearchText(const QString &s)
{
    if (m_search != s) {
        m_search = s;
        Q_EMIT searchTextChanged();
        refilter();
    }
}

void InventoryFilterModel::setSourceMask(int m)
{
    if (m_sourceMask != m) {
        m_sourceMask = m;
        Q_EMIT sourceMaskChanged();
        refilter();
    }
}

void InventoryFilterModel::setCategory(const QString &c)
{
    if (m_category != c) {
        m_category = c;
        Q_EMIT categoryChanged();
        invalidateFilter();
        Q_EMIT countChanged();
    }
}

void InventoryFilterModel::setSortMode(int m)
{
    if (m_sortMode != m) {
        m_sortMode = m;
        Q_EMIT sortModeChanged();
        invalidate();
    }
}

void InventoryFilterModel::setOrphansOnly(bool v)
{
    if (m_orphansOnly != v) {
        m_orphansOnly = v;
        Q_EMIT orphansOnlyChanged();
        refilter();
    }
}

void InventoryFilterModel::setRuntimesOnly(bool v)
{
    if (m_runtimesOnly != v) {
        m_runtimesOnly = v;
        Q_EMIT runtimesOnlyChanged();
        refilter();
    }
}

void InventoryFilterModel::setDuplicatesOnly(bool v)
{
    if (m_duplicatesOnly != v) {
        m_duplicatesOnly = v;
        Q_EMIT duplicatesOnlyChanged();
        refilter();
    }
}

bool InventoryFilterModel::acceptsExceptCategory(int row) const
{
    return accepts(row, true);
}

QVariantMap InventoryFilterModel::sourceCounts() const
{
    QVariantMap out;
    if (!sourceModel()) {
        return out;
    }
    QHash<int, int> counts;
    for (int row = 0; row < sourceModel()->rowCount(); ++row) {
        if (!accepts(row, false)) {
            continue;
        }
        if (!m_category.isEmpty() &&
            sourceModel()->data(sourceModel()->index(row, 0), ItemListModel::CategoryRole).toString() != m_category) {
            continue;
        }
        ++counts[sourceModel()->data(sourceModel()->index(row, 0), ItemListModel::SourceRole).toInt()];
    }
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        out.insert(QString::number(it.key()), it.value());
    }
    return out;
}

bool InventoryFilterModel::accepts(int row, bool checkSource) const
{
    const QAbstractItemModel *m = sourceModel();
    const QModelIndex idx = m->index(row, 0);
    if (m_duplicatesOnly && !m->data(idx, ItemListModel::DuplicateRole).toBool()) {
        return false;
    }
    if (m_runtimesOnly && m->data(idx, ItemListModel::KindRole).toInt() != int(Kind::Runtime)) {
        return false;
    }
    if (m_orphansOnly) {
        if (!m->data(idx, ItemListModel::OrphanRole).toBool()) {
            return false;
        }
    } else if (m_duplicatesOnly || m_runtimesOnly) {
        // these views show every match, whether or not the user chose it
    } else if (m_appsOnly && !m->data(idx, ItemListModel::ExplicitRole).toBool()) {
        return false;
    }
    if (checkSource && !(m_sourceMask & (1 << m->data(idx, ItemListModel::SourceRole).toInt()))) {
        return false;
    }
    if (!m_search.isEmpty()) {
        const bool hit = m->data(idx, ItemListModel::NameRole).toString().contains(m_search, Qt::CaseInsensitive) ||
                         m->data(idx, ItemListModel::SummaryRole).toString().contains(m_search, Qt::CaseInsensitive);
        if (!hit) {
            return false;
        }
    }
    return true;
}

bool InventoryFilterModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    Q_UNUSED(parent)
    if (!acceptsExceptCategory(row)) {
        return false;
    }
    return m_category.isEmpty() ||
           sourceModel()->data(sourceModel()->index(row, 0), ItemListModel::CategoryRole).toString() == m_category;
}

bool InventoryFilterModel::lessThan(const QModelIndex &l, const QModelIndex &r) const
{
    if (m_sortMode == 1) {
        return l.data(ItemListModel::InstalledSizeRole).toLongLong() >
               r.data(ItemListModel::InstalledSizeRole).toLongLong();
    }
    if (m_sortMode == 2) {
        return l.data(ItemListModel::ExclusiveSizeRole).toLongLong() >
               r.data(ItemListModel::ExclusiveSizeRole).toLongLong();
    }
    return QSortFilterProxyModel::lessThan(l, r);
}

QVariantList InventoryFilterModel::categories() const
{
    QVariantList out;
    if (!sourceModel()) {
        return out;
    }
    QMap<QString, int> counts;
    int total = 0;
    for (int row = 0; row < sourceModel()->rowCount(); ++row) {
        if (acceptsExceptCategory(row)) {
            ++total;
            ++counts[sourceModel()->data(sourceModel()->index(row, 0), ItemListModel::CategoryRole).toString()];
        }
    }
    out.append(QVariantMap{{QStringLiteral("name"), QString()}, {QStringLiteral("count"), total}});
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        out.append(QVariantMap{{QStringLiteral("name"), it.key()}, {QStringLiteral("count"), it.value()}});
    }
    return out;
}
} // namespace Wrangler

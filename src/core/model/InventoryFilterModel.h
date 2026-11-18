// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QSortFilterProxyModel>
#include <QVariantList>

namespace Wrangler
{
// Filtering for the Installed page: apps-only vs everything, search, source chips and category.
class InventoryFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(bool appsOnly READ appsOnly WRITE setAppsOnly NOTIFY appsOnlyChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(int sourceMask READ sourceMask WRITE setSourceMask NOTIFY sourceMaskChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY categoryChanged)
    // 0 = name, 1 = installed size, 2 = exclusive footprint (what removing it would really free)
    Q_PROPERTY(int sortMode READ sortMode WRITE setSortMode NOTIFY sortModeChanged)
    Q_PROPERTY(bool runtimesOnly READ runtimesOnly WRITE setRuntimesOnly NOTIFY runtimesOnlyChanged)
    Q_PROPERTY(bool orphansOnly READ orphansOnly WRITE setOrphansOnly NOTIFY orphansOnlyChanged)
    Q_PROPERTY(bool duplicatesOnly READ duplicatesOnly WRITE setDuplicatesOnly NOTIFY duplicatesOnlyChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QVariantMap sourceCounts READ sourceCounts NOTIFY countChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
  public:
    explicit InventoryFilterModel(QObject *parent = nullptr);

    void setSourceModel(QAbstractItemModel *model) override;

    bool appsOnly() const { return m_appsOnly; }
    void setAppsOnly(bool v);
    QString searchText() const { return m_search; }
    void setSearchText(const QString &s);
    int sourceMask() const { return m_sourceMask; }
    void setSourceMask(int m);
    QString category() const { return m_category; }
    void setCategory(const QString &c);
    int sortMode() const { return m_sortMode; }
    void setSortMode(int m);
    // Only runtimes and tools (Flatpak runtimes, snap bases, the runtimes game launchers keep), whoever chose them.
    bool runtimesOnly() const { return m_runtimesOnly; }
    void setRuntimesOnly(bool v);
    bool orphansOnly() const { return m_orphansOnly; }
    void setOrphansOnly(bool v);
    bool duplicatesOnly() const { return m_duplicatesOnly; }
    void setDuplicatesOnly(bool v);
    int count() const { return rowCount(); }

    // [{name, count}] for rows passing every filter except the category itself; "" = all.
    QVariantList categories() const;
    // source (as a number) -> how many rows pass every filter except which sources are switched on. These are the
    // numbers on the source chips, so a chip says how many you would see if you chose it.
    QVariantMap sourceCounts() const;

  Q_SIGNALS:
    void appsOnlyChanged();
    void searchTextChanged();
    void sourceMaskChanged();
    void categoryChanged();
    void sortModeChanged();
    void orphansOnlyChanged();
    void runtimesOnlyChanged();
    void duplicatesOnlyChanged();
    void categoriesChanged();
    void countChanged();

  protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &l, const QModelIndex &r) const override;

  private:
    bool acceptsExceptCategory(int row) const;
    bool accepts(int row, bool checkSource) const;
    void refilter();

    bool m_appsOnly = true;
    QString m_search;
    int m_sourceMask = 0xFFFF;
    QString m_category;
    int m_sortMode = 0;
    bool m_orphansOnly = false;
    bool m_runtimesOnly = false;
    bool m_duplicatesOnly = false;
};
} // namespace Wrangler

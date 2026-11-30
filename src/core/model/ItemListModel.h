// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "graph/SystemGraph.h"
#include "model/Item.h"

#include <QAbstractListModel>
#include <QVariantList>
#include <QVariantMap>
#include <memory>

namespace Wrangler
{
class ItemListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
  public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        VersionRole,
        SummaryRole,
        SourceRole,
        SourceNameRole,
        KindRole,
        KindNameRole,
        InstalledSizeRole,
        ExplicitRole,
        OriginRole,
        RefKeyRole,
        CategoryRole,
        CategoryReasonRole,
        DuplicateRole,
        DuplicateNoteRole,
        AppStreamIdRole,
        ExclusiveSizeRole,
        ExclusiveCountRole,
        OrphanRole,
        IconRole,       // theme name or file:// URL; empty if unknown
        SteamAppIdRole, // games: the Steam app id when known for sure, for ProtonDB
        PlatformRole,   // games: "linux", "windows" or ""
    };
    Q_ENUM(Role)

    explicit ItemListModel(QObject *parent = nullptr);

    void setBackend(Backend *backend);
    Backend *backend() const { return m_backend; }

    Q_INVOKABLE void reload();
    // Counts and sizes per source for the Overview page.
    Q_INVOKABLE QVariantList sourceStats() const;
    // Everything the detail page needs about one item ("<source>:<id>" key), or an empty map.
    Q_INVOKABLE QVariantMap details(const QString &refKey) const;
    // Flatpak permission overrides are handled by Plasma's Flatpak KCM; these find it and open it on one app.
    Q_INVOKABLE QString flatpakAppId(const QString &refKey) const; // "" unless it is a Flatpak application
    Q_INVOKABLE bool flatpakKcmAvailable() const;
    Q_INVOKABLE bool openFlatpakPermissions(const QString &refKey) const;
    Q_INVOKABLE QStringList filesFor(const QString &refKey) const;
    Q_INVOKABLE int duplicateCount() const;
    Q_INVOKABLE QString findKeyByName(const QString &name) const; // first exact (case-insensitive) match, or ""

    // Manual categorisation. Overrides are saved to the overrides file and applied immediately.
    Q_INVOKABLE bool setOverride(const QString &refKey, const QString &kindKey, const QString &category);
    // Removes the override, then reloads so the automatic rules decide again.
    Q_INVOKABLE bool clearOverride(const QString &refKey);
    Q_INVOKABLE QVariantList kindChoices() const;    // [{key, name}]
    Q_INVOKABLE QStringList categoryChoices() const; // taxonomy plus any category already in use
    Q_INVOKABLE QString nextUncategorised(const QString &afterRefKey) const; // "" when none are left
    Q_INVOKABLE int uncategorisedCount() const;

    void setOverridesFile(const QString &file) { m_overridesFile = file; }

    // Graph insight (phase 2). Row N of this model is node N of the graph.
    std::shared_ptr<const SystemGraph> graph() const { return m_graph; }
    Q_INVOKABLE QVariantList whyChains(const QString &refKey) const;      // [[{key,name,sourceName,source}]]
    Q_INVOKABLE QVariantList dependenciesOf(const QString &refKey) const; // [{key,name,type,label,optional,...}]
    Q_INVOKABLE QVariantList dependentsOf(const QString &refKey) const;
    Q_INVOKABLE QVariantList alsoInstalledAs(const QString &refKey) const; // same app from other sources
    Q_INVOKABLE int orphanCount() const;
    Q_INVOKABLE qint64 orphanSize() const;
    // Sunburst/treemap data: source > category > item, weighted by installed size.
    // `hiddenSources` are source numbers as strings ("5"); `hiddenCategories` are category names, hidden in every
    // source at once. Both default to nothing hidden.
    Q_INVOKABLE QVariantMap mapTree(bool appsOnly, const QStringList &hiddenSources = {},
                                    const QStringList &hiddenCategories = {}) const;
    // What the map could hide, biggest first: [{kind: "source"|"category", id, name, size, count}], for the same items
    // mapTree(appsOnly) would draw.
    Q_INVOKABLE QVariantList mapFilters(bool appsOnly) const;

    static QString refKey(const ItemRef &ref);
    ItemRef itemRef(const QString &refKey) const; // invalid ref (empty id) when unknown

    int count() const { return int(m_items.size()); }
    bool loading() const { return m_loading; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  Q_SIGNALS:
    void countChanged();
    void overridesChanged();
    void graphChanged();
    void loadingChanged();

  private:
    Backend *m_backend = nullptr;
    QList<Item> m_items;
    QHash<QString, int> m_rowByKey;
    QString m_overridesFile;
    std::shared_ptr<const SystemGraph> m_graph;
    QVariantMap linkMap(const SystemGraph::Link &l) const;
    bool m_loading = false;
};
} // namespace Wrangler

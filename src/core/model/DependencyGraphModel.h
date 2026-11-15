// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "graph/EgoGraph.h"
#include "graph/GraphLayout.h"
#include "graph/SystemGraph.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVariantList>

#include <memory>

namespace Wrangler
{
class ItemListModel;

// Feeds the GraphView: an ego graph around one item, laid out off the UI thread.
class DependencyGraphModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject *inventory READ inventory WRITE setInventory NOTIFY inventoryChanged)
    Q_PROPERTY(QString refKey READ refKey WRITE setRefKey NOTIFY refKeyChanged)
    Q_PROPERTY(int direction READ direction WRITE setDirection NOTIFY directionChanged) // 0 needs, 1 needed by, 2 both
    Q_PROPERTY(int depth READ depth WRITE setDepth NOTIFY depthChanged)
    Q_PROPERTY(bool includeOptional READ includeOptional WRITE setIncludeOptional NOTIFY includeOptionalChanged)
    // Item keys drawn as "will be removed" (red) in the removal preview.
    Q_PROPERTY(QStringList highlightKeys READ highlightKeys WRITE setHighlightKeys NOTIFY highlightKeysChanged)
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList edges READ edges NOTIFY layoutChanged)
    Q_PROPERTY(double contentWidth READ contentWidth NOTIFY layoutChanged)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // True when the graph was truncated or Graphviz failed: show the list instead.
    Q_PROPERTY(bool useList READ useList NOTIFY layoutChanged)
    Q_PROPERTY(QString message READ message NOTIFY layoutChanged)
  public:
    explicit DependencyGraphModel(QObject *parent = nullptr);

    QObject *inventory() const;
    void setInventory(QObject *inv);
    QString refKey() const { return m_refKey; }
    void setRefKey(const QString &k);
    int direction() const { return m_direction; }
    void setDirection(int d);
    int depth() const { return m_depth; }
    void setDepth(int d);
    QStringList highlightKeys() const { return m_highlight; }
    void setHighlightKeys(const QStringList &keys);
    bool includeOptional() const { return m_includeOptional; }
    void setIncludeOptional(bool v);

    QVariantList nodes() const { return m_nodes; }
    QVariantList edges() const { return m_edges; }
    double contentWidth() const { return m_size.width(); }
    double contentHeight() const { return m_size.height(); }
    bool busy() const { return m_busy; }
    bool useList() const { return m_useList; }
    QString message() const { return m_message; }

    // Open a "+N more" placeholder.
    Q_INVOKABLE void expand(const QString &moreKey);
    Q_INVOKABLE void refresh();

    // Synchronous, for tests: the ego graph and node-key mapping without a layout.
    static QVariantMap nodeData(const SystemGraph &g, const EgoNode &n, const QRectF &r, bool leftToRight);

  Q_SIGNALS:
    void inventoryChanged();
    void refKeyChanged();
    void directionChanged();
    void depthChanged();
    void includeOptionalChanged();
    void highlightKeysChanged();
    void layoutChanged();
    void busyChanged();

  private:
    QPointer<QObject> m_inventory;
    QString m_refKey;
    int m_direction = 0;
    int m_depth = 1;
    bool m_includeOptional = false;
    QSet<QString> m_expanded;
    QStringList m_highlight;

    QVariantList m_nodes, m_edges;
    QSizeF m_size;
    bool m_busy = false;
    bool m_useList = false;
    QString m_message;
    int m_generation = 0;
};
} // namespace Wrangler

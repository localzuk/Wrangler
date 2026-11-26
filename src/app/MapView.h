// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "graph/MapLayout.h"

#include <QQuickPaintedItem>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

using namespace Wrangler;

// Sunburst or treemap of everything installed (source > category > item). Click a group to zoom in,
// click an item to open it, click the centre / breadcrumb to zoom out.
class MapView : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantMap tree READ tree WRITE setTree NOTIFY treeChanged)
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY modeChanged) // 0 treemap, 1 sunburst
    // Draw big blocks less big so the others can be seen (see mapShares); off, areas are exactly to scale.
    Q_PROPERTY(bool balanced READ balanced WRITE setBalanced NOTIFY balancedChanged)
    Q_PROPERTY(QString hoverText READ hoverText NOTIFY hoverTextChanged)
    Q_PROPERTY(QString focusPath READ focusPath NOTIFY focusChanged)
    // Where the map is zoomed to, as the names below the root ("Native", "Utilities"); empty is the whole map.
    Q_PROPERTY(QStringList focusNames READ focusNames WRITE setFocusNames NOTIFY focusChanged)
    Q_PROPERTY(bool canZoomOut READ canZoomOut NOTIFY focusChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY colorsChanged)
  public:
    explicit MapView(QQuickItem *parent = nullptr);

    QVariantMap tree() const { return m_treeData; }
    void setTree(const QVariantMap &t);
    int mode() const { return m_mode; }
    void setMode(int m);
    bool balanced() const { return m_balanced; }
    void setBalanced(bool on);
    QString hoverText() const { return m_hover; }
    QString focusPath() const;
    QStringList focusNames() const { return m_focusNames; }
    void setFocusNames(const QStringList &names);
    bool canZoomOut() const { return m_focus != 0; }
    QColor textColor() const { return m_text; }
    void setTextColor(const QColor &c);
    QColor backgroundColor() const { return m_bg; }
    void setBackgroundColor(const QColor &c);

    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void resetZoom();

    void paint(QPainter *painter) override;

  Q_SIGNALS:
    void treeChanged();
    void modeChanged();
    void balancedChanged();
    void hoverTextChanged();
    void focusChanged();
    void colorsChanged();
    void itemActivated(const QString &refKey);
    // Clicking a block with children asks to zoom into it, and clicking the way-back centre asks to zoom out. The map
    // does not change its own focus for these: the page stack does, so Back works like everywhere else.
    void zoomRequested(const QStringList &names);
    void zoomOutRequested();

  protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

  private:
    static constexpr int Levels = 3;
    struct Geometry {
        QPointF centre;
        double outer = 0, hole = 0, ring = 0;
    };
    Geometry sunburstGeometry() const;
    void relayout();
    int hit(const QPointF &p) const; // node index or -1; -2 = centre hole
    QColor colorFor(int node) const;
    QString describe(int node) const;
    void setHover(const QString &text, int node);

    QVariantMap m_treeData;
    MapTree m_tree;
    int m_mode = 0;
    bool m_balanced = true;
    int m_focus = 0;
    QStringList m_focusNames;
    void applyFocusNames();
    void syncNames();
    int m_hoverNode = -1;
    QString m_hover;
    QColor m_text{Qt::black};
    QColor m_bg{Qt::white};
    QList<TreemapCell> m_cells;
    QList<SunburstArc> m_arcs;
    QPointF m_pressPos;
};

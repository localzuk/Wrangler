// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// Draws every edge of the dependency graph in one batch: cubic Bezier splines plus arrowheads.
class GraphEdgesItem : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList edges READ edges WRITE setEdges NOTIFY edgesChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(QColor optionalColor READ optionalColor WRITE setOptionalColor NOTIFY colorChanged)
  public:
    explicit GraphEdgesItem(QQuickItem *parent = nullptr);

    QVariantList edges() const { return m_edges; }
    void setEdges(const QVariantList &e);
    QColor color() const { return m_color; }
    void setColor(const QColor &c);
    QColor optionalColor() const { return m_optional; }
    void setOptionalColor(const QColor &c);

    void paint(QPainter *painter) override;

  Q_SIGNALS:
    void edgesChanged();
    void colorChanged();

  private:
    QVariantList m_edges;
    QColor m_color{Qt::gray};
    QColor m_optional{Qt::gray};
};

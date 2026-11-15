// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GraphEdgesItem.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include <cmath>

GraphEdgesItem::GraphEdgesItem(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
}

void GraphEdgesItem::setEdges(const QVariantList &e)
{
    m_edges = e;
    Q_EMIT edgesChanged();
    update();
}

void GraphEdgesItem::setColor(const QColor &c)
{
    if (m_color != c) {
        m_color = c;
        Q_EMIT colorChanged();
        update();
    }
}

void GraphEdgesItem::setOptionalColor(const QColor &c)
{
    if (m_optional != c) {
        m_optional = c;
        Q_EMIT colorChanged();
        update();
    }
}

void GraphEdgesItem::paint(QPainter *p)
{
    p->setRenderHint(QPainter::Antialiasing);
    for (const QVariant &ev : std::as_const(m_edges)) {
        const QVariantMap e = ev.toMap();
        const QVariantList raw = e.value(QStringLiteral("points")).toList();
        if (raw.size() < 4) {
            continue;
        }
        QList<QPointF> pts;
        for (const QVariant &v : raw) {
            pts.append(v.toPointF());
        }
        const bool dashed = e.value(QStringLiteral("dashed")).toBool();
        QPen pen(dashed ? m_optional : m_color, 1.4);
        if (dashed) {
            pen.setStyle(Qt::DashLine);
        }
        p->setPen(pen);
        p->setBrush(Qt::NoBrush);

        QPainterPath path(pts.first());
        for (qsizetype i = 1; i + 2 < pts.size(); i += 3) {
            path.cubicTo(pts[i], pts[i + 1], pts[i + 2]);
        }
        p->drawPath(path);

        // Arrowhead at the tail end of the last segment.
        const QPointF tip = pts.last();
        QPointF from = pts[pts.size() - 2];
        if (from == tip && pts.size() > 2) {
            from = pts[pts.size() - 3];
        }
        const double angle = std::atan2(tip.y() - from.y(), tip.x() - from.x());
        const double len = 8, spread = 0.45;
        QPolygonF head;
        head << tip << tip - QPointF(len * std::cos(angle - spread), len * std::sin(angle - spread))
             << tip - QPointF(len * std::cos(angle + spread), len * std::sin(angle + spread));
        p->setPen(Qt::NoPen);
        p->setBrush(dashed ? m_optional : m_color);
        p->drawPolygon(head);
    }
}

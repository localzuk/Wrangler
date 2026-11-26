// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MapView.h"

#include "model/SourceColors.h"

#include <QHoverEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

namespace
{
QColor sourceBase(int source)
{
    return Wrangler::sourceColor(source);
}
} // namespace

MapView::MapView(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAntialiasing(true);
}

void MapView::setTree(const QVariantMap &t)
{
    m_treeData = t;
    m_tree = MapTree::fromVariant(t);
    m_focus = 0;
    applyFocusNames(); // the same place in the new data, if it still exists
    m_hoverNode = -1;
    m_hover.clear();
    relayout();
    Q_EMIT treeChanged();
    Q_EMIT focusChanged();
    Q_EMIT hoverTextChanged();
}

void MapView::syncNames()
{
    m_focusNames.clear();
    for (int p : m_tree.pathTo(m_focus)) {
        if (p != 0) {
            m_focusNames << m_tree.nodes.at(p).name;
        }
    }
}

void MapView::applyFocusNames()
{
    int n = 0;
    for (const QString &name : std::as_const(m_focusNames)) {
        int next = -1;
        if (n >= 0 && n < m_tree.nodes.size()) {
            for (int child : m_tree.nodes.at(n).children) {
                if (m_tree.nodes.at(child).name == name) {
                    next = child;
                    break;
                }
            }
        }
        if (next < 0) {
            break; // gone from this data: stay at the deepest place that still exists
        }
        n = next;
    }
    m_focus = n;
}

void MapView::setFocusNames(const QStringList &names)
{
    if (names == m_focusNames) {
        return;
    }
    m_focusNames = names;
    applyFocusNames();
    m_hoverNode = -1;
    m_hover.clear();
    relayout();
    Q_EMIT focusChanged();
    Q_EMIT hoverTextChanged();
}

void MapView::setMode(int m)
{
    if (m_mode != m) {
        m_mode = m;
        relayout();
        Q_EMIT modeChanged();
    }
}

void MapView::setTextColor(const QColor &c)
{
    m_text = c;
    Q_EMIT colorsChanged();
    update();
}

void MapView::setBackgroundColor(const QColor &c)
{
    m_bg = c;
    Q_EMIT colorsChanged();
    update();
}

void MapView::setBalanced(bool on)
{
    if (m_balanced != on) {
        m_balanced = on;
        m_hoverNode = -1;
        relayout();
        Q_EMIT balancedChanged();
    }
}

QString MapView::focusPath() const
{
    if (m_focus < 0 || m_focus >= m_tree.nodes.size()) {
        return {};
    }
    QStringList names;
    for (int n : m_tree.pathTo(m_focus)) {
        names << m_tree.nodes.at(n).name;
    }
    return names.join(QStringLiteral(" › "));
}

void MapView::zoomOut()
{
    if (m_focus > 0) {
        m_focus = m_tree.nodes.at(m_focus).parent;
        syncNames();
        relayout();
        Q_EMIT focusChanged();
    }
}

void MapView::resetZoom()
{
    if (m_focus != 0) {
        m_focus = 0;
        m_focusNames.clear();
        relayout();
        Q_EMIT focusChanged();
    }
}

MapView::Geometry MapView::sunburstGeometry() const
{
    Geometry g;
    g.centre = QPointF(width() / 2, height() / 2);
    g.outer = std::max(10.0, std::min(width(), height()) / 2 - 6);
    g.hole = g.outer * 0.2;
    g.ring = (g.outer - g.hole) / Levels;
    return g;
}

void MapView::relayout()
{
    m_cells.clear();
    m_arcs.clear();
    if (!m_tree.nodes.isEmpty()) {
        if (m_mode == 0) {
            m_cells = treemapLayout(m_tree, m_focus, QRectF(0, 0, width(), height()), 2, 16, 2, m_balanced);
        } else {
            m_arcs = sunburstLayout(m_tree, m_focus, Levels, 0.004, m_balanced);
        }
    }
    update();
}

void MapView::geometryChange(const QRectF &n, const QRectF &o)
{
    QQuickPaintedItem::geometryChange(n, o);
    relayout();
}

QColor MapView::colorFor(int node) const
{
    const MapTree::Node &n = m_tree.nodes.at(node);
    QColor base = sourceBase(n.source);
    // Vary lightness per category/item so neighbours are distinguishable but stay in their source's hue.
    const uint h = qHash(n.name);
    const int steps = int(h % 5);
    QColor c = base.lighter(100 + steps * 8 + (n.depth >= 3 ? 20 : 0));
    return c;
}

QString MapView::describe(int node) const
{
    const MapTree::Node &n = m_tree.nodes.at(node);
    return QStringLiteral("%1 — %2").arg(n.name, QLocale().formattedDataSize(qint64(n.value)));
}

int MapView::hit(const QPointF &p) const
{
    if (m_mode == 0) {
        for (qsizetype i = m_cells.size() - 1; i >= 0; --i) { // deepest/latest first
            if (m_cells.at(i).rect.contains(p)) {
                return m_cells.at(i).node;
            }
        }
        return -1;
    }
    const Geometry g = sunburstGeometry();
    const QPointF d = p - g.centre;
    const double r = std::hypot(d.x(), d.y());
    if (r < g.hole) {
        return -2;
    }
    const int level = int((r - g.hole) / g.ring);
    if (level >= Levels) {
        return -1;
    }
    double a = std::atan2(d.x(), -d.y()); // clockwise from 12 o'clock
    if (a < 0) {
        a += 2 * M_PI;
    }
    for (const SunburstArc &arc : m_arcs) {
        if (arc.level == level && a >= arc.start && a < arc.start + arc.span) {
            return arc.node;
        }
    }
    return -1;
}

void MapView::setHover(const QString &text, int node)
{
    if (m_hover != text || m_hoverNode != node) {
        m_hover = text;
        m_hoverNode = node;
        Q_EMIT hoverTextChanged();
        update();
    }
}

void MapView::hoverMoveEvent(QHoverEvent *e)
{
    const int n = hit(e->position());
    if (n >= 0) {
        setHover(describe(n), n);
    } else if (n == -2) {
        setHover(m_focus == 0 ? QString() : tr("Zoom out"), -2);
    } else {
        setHover({}, -1);
    }
}

void MapView::hoverLeaveEvent(QHoverEvent *)
{
    setHover({}, -1);
}

void MapView::mousePressEvent(QMouseEvent *e)
{
    m_pressPos = e->position();
    e->accept();
}

void MapView::mouseReleaseEvent(QMouseEvent *e)
{
    if ((e->position() - m_pressPos).manhattanLength() > 6) {
        return;
    }
    const int n = hit(e->position());
    if (n == -2) {
        if (m_focus != 0) {
            Q_EMIT zoomOutRequested();
        }
    } else if (n >= 0) {
        const MapTree::Node &node = m_tree.nodes.at(n);
        if (!node.key.isEmpty() && node.children.isEmpty()) {
            Q_EMIT itemActivated(node.key);
        } else if (!node.children.isEmpty()) {
            QStringList names;
            for (int p : m_tree.pathTo(n)) {
                if (p != 0) {
                    names << m_tree.nodes.at(p).name;
                }
            }
            Q_EMIT zoomRequested(names);
        }
    }
}

void MapView::paint(QPainter *p)
{
    p->setRenderHint(QPainter::Antialiasing);
    p->fillRect(QRectF(0, 0, width(), height()), m_bg);
    if (m_tree.nodes.isEmpty()) {
        return;
    }
    QFont f = p->font();
    f.setPixelSize(11);
    p->setFont(f);

    if (m_mode == 0) {
        for (const TreemapCell &c : std::as_const(m_cells)) {
            const bool hovered = c.node == m_hoverNode;
            QColor col = colorFor(c.node);
            if (c.level == 0 && !m_tree.nodes.at(c.node).children.isEmpty()) {
                col = col.darker(130); // group backdrop, children paint over it
            }
            p->setPen(QPen(m_bg, 1));
            p->setBrush(hovered ? col.lighter(125) : col);
            p->drawRect(c.rect);
            const MapTree::Node &n = m_tree.nodes.at(c.node);
            if (c.rect.width() > 46 && c.rect.height() > 15) {
                p->setPen(col.lightness() > 150 ? Qt::black : Qt::white);
                // The size is written on the block where it fits: on the one line of a group's heading (the only line
                // it has), under the name on any other block.
                const QString size = QLocale().formattedDataSize(qint64(n.value), 1);
                const int room = int(c.rect.width()) - 8;
                const bool heading = c.level == 0 && !n.children.isEmpty();
                const QString line =
                    heading && p->fontMetrics().horizontalAdvance(n.name + QStringLiteral(" · ") + size) <= room
                        ? n.name + QStringLiteral(" · ") + size
                        : p->fontMetrics().elidedText(n.name, Qt::ElideRight, room);
                p->drawText(c.rect.adjusted(4, 1, -3, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextSingleLine, line);
                if (!heading && c.rect.height() > 30 && p->fontMetrics().horizontalAdvance(size) <= room) {
                    p->drawText(c.rect.adjusted(4, 15, -3, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextSingleLine, size);
                }
            }
        }
    } else {
        const Geometry g = sunburstGeometry();
        for (const SunburstArc &a : std::as_const(m_arcs)) {
            const double rin = g.hole + a.level * g.ring + 1;
            const double rout = g.hole + (a.level + 1) * g.ring - 1;
            const QRectF outerRect(g.centre.x() - rout, g.centre.y() - rout, 2 * rout, 2 * rout);
            const QRectF innerRect(g.centre.x() - rin, g.centre.y() - rin, 2 * rin, 2 * rin);
            const double qs = 90.0 - a.start * 180.0 / M_PI;
            const double qspan = -a.span * 180.0 / M_PI;
            QPainterPath path;
            path.arcMoveTo(outerRect, qs);
            path.arcTo(outerRect, qs, qspan);
            path.arcTo(innerRect, qs + qspan, -qspan);
            path.closeSubpath();
            QColor col = colorFor(a.node);
            p->setPen(QPen(m_bg, 1));
            p->setBrush(a.node == m_hoverNode ? col.lighter(125) : col);
            p->drawPath(path);
        }
        // Centre: where you are, and a way back.
        p->setPen(QPen(m_text.lighter(180), 1));
        p->setBrush(m_hoverNode == -2 && m_focus != 0 ? m_bg.darker(108) : m_bg);
        p->drawEllipse(g.centre, g.hole - 2, g.hole - 2);
        p->setPen(m_text);
        const MapTree::Node &fn = m_tree.nodes.at(m_focus);
        const QRectF textRect(g.centre.x() - g.hole + 6, g.centre.y() - g.hole / 2, 2 * g.hole - 12, g.hole);
        p->drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap,
                    fn.name + QLatin1Char('\n') + QLocale().formattedDataSize(qint64(fn.value)));
    }
}

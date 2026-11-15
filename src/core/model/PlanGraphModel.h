// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QSizeF>
#include <QVariantList>
#include <QVariantMap>

namespace Wrangler
{
// A small graph for an install preview: what would be added (green), upgraded, and what it needs that is already
// installed. Same properties as DependencyGraphModel, so the same GraphView draws it.
class PlanGraphModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap spec READ spec WRITE setSpec NOTIFY specChanged)
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList edges READ edges NOTIFY layoutChanged)
    Q_PROPERTY(double contentWidth READ contentWidth NOTIFY layoutChanged)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool useList READ useList NOTIFY layoutChanged)
    Q_PROPERTY(QString message READ message NOTIFY layoutChanged)
  public:
    explicit PlanGraphModel(QObject *parent = nullptr) : QObject(parent) {}

    // {nodes: [{id, label, sub, state: "target"|"new"|"upgrade"|"installed", source}], edges: [{from, to, dashed?}]}
    QVariantMap spec() const { return m_spec; }
    void setSpec(const QVariantMap &spec);
    QVariantList nodes() const { return m_nodes; }
    QVariantList edges() const { return m_edges; }
    double contentWidth() const { return m_size.width(); }
    double contentHeight() const { return m_size.height(); }
    bool busy() const { return m_busy; }
    bool useList() const { return m_useList; }
    QString message() const { return m_message; }
    Q_INVOKABLE void expand(const QString &) {} // GraphView calls this for "+N more" nodes; plans have none

  Q_SIGNALS:
    void specChanged();
    void layoutChanged();
    void busyChanged();

  private:
    QVariantMap m_spec;
    QVariantList m_nodes, m_edges;
    QSizeF m_size;
    bool m_busy = false, m_useList = false;
    QString m_message;
    int m_generation = 0;
};
} // namespace Wrangler

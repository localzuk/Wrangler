// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImageController.h"
#include "model/DependencyGraphModel.h"
#include "model/RemovalController.h"

#include <QtQml/qqmlregistration.h>

// Expose QML-free core types to QML.
struct DependencyGraphModelForeign {
    Q_GADGET
    QML_FOREIGN(Wrangler::DependencyGraphModel)
    QML_NAMED_ELEMENT(DependencyGraphModel)
};

struct AppImageControllerForeign {
    Q_GADGET
    QML_FOREIGN(Wrangler::AppImageController)
    QML_NAMED_ELEMENT(AppImageController)
    QML_UNCREATABLE("Created by the application")
};

#include "model/SourceColors.h"

#include <QObject>

// The palette in model/SourceColors.h, for QML (badges, graph nodes). One list, shared with the map's painter.
class SourceColorsQml : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(SourceColors)
    QML_SINGLETON
  public:
    using QObject::QObject;
    Q_INVOKABLE QColor source(int s) const { return Wrangler::sourceColor(s); }
    Q_PROPERTY(QColor added READ added CONSTANT)
    Q_PROPERTY(QColor upgraded READ upgraded CONSTANT)
    Q_PROPERTY(QColor removed READ removed CONSTANT)
    QColor added() const { return Wrangler::statusAddedColor(); }
    QColor upgraded() const { return Wrangler::statusUpgradedColor(); }
    QColor removed() const { return Wrangler::statusRemovedColor(); }
};

#include <QSortFilterProxyModel>

// Shows a list model the other way up, so the newest row (the last one added) comes first. Lists that grow at the
// end, like the task queue, can then be laid out top-down and open at the top, with the newest row in view.
class NewestFirstModel : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
  public:
    explicit NewestFirstModel(QObject *parent = nullptr)
        : QSortFilterProxyModel(parent)
    {
        setDynamicSortFilter(true);
        sort(0, Qt::AscendingOrder);
    }

  protected:
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override { return left.row() > right.row(); }
};

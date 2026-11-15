// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"
#include "model/Item.h"

#include <QStringList>

namespace Wrangler
{

struct InstallPlan {
    QList<ItemRef> toInstall;
    QList<ItemRef> toUpgrade;
    QList<ItemRef> toRemove;
    qint64 downloadBytes = 0;
    qint64 installDeltaBytes = 0;
    QStringList warnings;
};
} // namespace Wrangler

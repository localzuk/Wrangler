// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Item.h"

namespace Wrangler
{
// Groups applications that are the same app installed from different sources ("Krita" as pacman + Flatpak).
// Matching: AppStream ID first, then a normalised name. Every application belongs to exactly one entity.
QList<AppEntity> buildAppEntities(const QList<Item> &items);

// Entities whose members span more than one source (pacman and AUR count as one source).
QList<AppEntity> crossSourceDuplicates(const QList<Item> &items);
} // namespace Wrangler

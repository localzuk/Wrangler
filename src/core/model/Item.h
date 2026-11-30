// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Types.h"

#include <QHashFunctions>
#include <QList>
#include <QString>
#include <QStringList>

namespace Wrangler
{
struct ItemRef {
    Source source = Source::Native;
    QString id;

    friend bool operator==(const ItemRef &, const ItemRef &) = default;
    friend size_t qHash(const ItemRef &r, size_t seed = 0) noexcept { return qHashMulti(seed, int(r.source), r.id); }
};

struct Item {
    ItemRef ref;
    QString name;
    QString version;
    QString summary;
    qint64 installedSize = 0;
    qint64 downloadSize = 0;
    Kind kind = Kind::Data;
    bool explicitlyInstalled = false;
    QString category;
    QString appstreamId;
    QString icon;
    QString origin; // repo / remote / channel / path

    // Inputs for the categoriser, filled by backends.
    QStringList groups;            // pacman groups
    QStringList desktopCategories; // freedesktop Categories= of an owned .desktop file
    bool hasDesktopEntry = false;
    bool terminalApp = false;
    QStringList pathHints; // "bin", "lib", "fonts", "modules", "headers"
    bool foreign = false;  // pacman package not found in any sync repo

    // Extra metadata shown on the detail page.
    QString path; // AppImage file, Flatpak deploy dir, ...
    QString sha256;
    QString confinement;
    // Games: the Steam app id when known for sure (for ProtonDB), how it was found ("steam", "umu", "name"), and how
    // the game runs here: "linux" (native), "windows" (through Wine or Proton) or "" (unknown). See GameEntry.
    QString steamAppId;
    QString steamAppIdFrom;
    QString platform;

    // Set by post-processing.
    QString categoryReason;
    bool duplicate = false;
    QString duplicateNote;
    QList<ItemRef> duplicateOthers; // the other copies of the same app (cross-source duplicates)
};

struct Edge {
    ItemRef from;
    ItemRef to;
    EdgeType type = EdgeType::Depends;
    QString label; // e.g. the virtual provide that was resolved
};

struct Inventory {
    QList<Item> items;
    QList<Edge> edges;
};

// "Krita" spanning native + flatpak + snap.
struct AppEntity {
    QString key; // appstream id or heuristic key
    QList<ItemRef> members;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace Wrangler
{
// App icons for the UI. Everything here returns a string QML's icon item understands: a theme icon name
// ("krita"), or a file:// URL for an image on disk. An empty string means "no icon known", and the UI then
// shows a generic one. Nothing here runs anything or touches the network.
namespace IconSource
{
// A desktop entry's Icon= value: a theme name stays a name, an absolute path that exists becomes a file URL.
// `${SNAP}` / `$SNAP` in the value is replaced by `snapRoot` when given.
QString fromDesktopValue(const QString &value, const QString &snapRoot = {});

// The best image for `name` inside an icon theme laid out like <root>/icons/hicolor/<size>/apps/<name>.png|svg
// (also "scalable"). Scalable images win; otherwise the largest raster up to 512px. Empty when there is none.
QString findInThemeRoots(const QStringList &roots, const QString &name);

// A file URL for an existing local path, or empty.
QString fileUrl(const QString &path);

// Flatpak application: its own deployed icon (<deploy>/files/share/icons/...).
QString forFlatpak(const QString &deployDir, const QString &appId);

// Snap: what snapd reported ("icon"), else meta/gui/icon.* of the snap, else the desktop entry's Icon=.
QString forSnap(const QString &snapName, const QString &snapdIcon, const QString &desktopIconValue);
} // namespace IconSource
} // namespace Wrangler

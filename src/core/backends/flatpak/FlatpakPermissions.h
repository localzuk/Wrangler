// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace Wrangler
{
// Wrangler does not edit Flatpak permission overrides itself: Plasma's Flatpak KCM (flatpak-kcm) already does, and
// does it well. This only finds the KCM and opens it on the right app.
namespace FlatpakPermissions
{
// The application id to open the KCM on for an item id ("app/org.kde.krita/x86_64/stable@system"); empty for
// runtimes and anything that is not a Flatpak app, because only apps have permissions to override.
QString appIdForItem(const QString &itemId);

// The command that opens the KCM on that app, e.g. {"kcmshell6", "kcm_flatpak", "--args", "org.kde.krita"}.
QStringList command(const QString &appId);

// Whether the KCM is installed (looked for in the Plasma KCM plugin folders), so the UI can say how to get it
// instead of offering a button that does nothing.
bool available(const QStringList &extraPluginDirs = {});

// Starts the KCM detached. False if the application id is not a plain Flatpak application id.
bool open(const QString &appId);
} // namespace FlatpakPermissions
} // namespace Wrangler

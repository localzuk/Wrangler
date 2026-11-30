// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantList>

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

// One thing a sandboxed app may do, in plain words, like Discover's permission list. `group` is one of "network",
// "files", "devices", "display", "sound", "services" or "features"; `broad` marks access that weakens the sandbox a
// lot (all your files, every device, any program in your session).
struct Entry {
    QString group;
    QString icon; // a Breeze icon name
    QString title;
    QString detail;
    bool broad = false;
    bool operator==(const Entry &) const = default;
};
// From a Flatpak metadata keyfile, or the `flatpak info --show-permissions` output, which has the same sections:
// [Context], [Session Bus Policy] and [System Bus Policy]. Portals and the app's own data folder are not listed:
// every app has them, and a portal always asks first.
QList<Entry> describe(const QString &metadata);
// For QML: [{group, groupName, icon, title, detail, broad}].
QVariantList toVariant(const QList<Entry> &entries);
QString groupName(const QString &group);
// What an installed app may do now, including overrides made in System Settings: `flatpak info --show-permissions`.
// Blocking (a short local process); empty when it cannot be read.
QString installedPermissions(const QString &itemId);
} // namespace FlatpakPermissions
} // namespace Wrangler

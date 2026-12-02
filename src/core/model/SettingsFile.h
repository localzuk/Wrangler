// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace Wrangler::SettingsFile
{
// Where Wrangler keeps its own settings (preferences, manual categories, the AppImage records): an INI file written
// with QSettings, in ~/.config/wrangler/. Not ~/.config/wranglerrc: that is the name KDE Frameworks give the app's
// KConfig file, and KConfig reads QSettings' "group\key" lines as escape sequences and would rewrite them.
QString defaultPath();
// Where Wrangler 0.17 and older kept them.
QString legacyPath();

enum class Migration {
    NotNeeded, // nothing to move, or the new file already exists
    Moved,
    Failed, // the settings stay where they were
};
// Moves Wrangler's settings from `legacy` to `target` when `target` does not exist yet: the file is copied as it is,
// then Wrangler's sections are taken out of `legacy`, which is removed if nothing else is left in it.
Migration migrate(const QString &legacy, const QString &target);
} // namespace Wrangler::SettingsFile

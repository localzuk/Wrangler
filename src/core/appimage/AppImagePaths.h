// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace Wrangler
{
// Every location the AppImage manager touches, so tests and `--sandbox` runs never hit the real home.
struct AppImagePaths {
    QString library;          // ~/Applications
    QStringList scanFolders;  // where to look for strays; the library comes first
    QString applications;     // ~/.local/share/applications
    QString icons;            // ~/.local/share/icons/hicolor
    QString autostart;        // ~/.config/autostart
    QString desktop;          // the user's Desktop folder
    QStringList relatedRoots; // where an app may keep its settings: ~/.config, ~/.local/share, ~/.cache
    QString configFile;       // per-app settings, INI
    QString cacheFile;        // scan cache
    bool useTrash = true;     // false: delete outright (tests)
    QString refreshCommand = QStringLiteral("kbuildsycoca6"); // empty: skip

    QString previousDir() const { return library + QStringLiteral("/.wrangler-previous"); }
    QString updateDir() const { return library + QStringLiteral("/.wrangler-update"); }

    // The library the user picked (and folders that once were the library and still hold AppImages) live in the same
    // settings file as the per-app options. applyConfig() makes them take effect; it changes nothing if none is saved.
    void applyConfig();
    static bool saveLibrary(const QString &configFile, const QString &library, const QStringList &alsoScan);
    static QStringList savedExtraFolders(const QString &configFile);

    static AppImagePaths forHome();
    // Everything under `root`; nothing outside it is read or written.
    static AppImagePaths sandbox(const QString &root);
};
} // namespace Wrangler

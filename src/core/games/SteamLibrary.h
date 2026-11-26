// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "games/GameScanner.h"

namespace Wrangler
{
// A game Steam knows to be in the library, installed or not.
struct SteamGame {
    QString appid;
    QString name;
    QString icon;        // image file on disk; may be empty
    QString oslist;      // as Steam states it: "windows,macos,linux"; may be empty
    QString description; // the short one Steam saved when its library page was opened here; may be empty, may be HTML
    bool flatpak = false;
    bool snap = false;
};

// Reads what Steam has cached on this machine: appcache/appinfo.vdf for names and kinds, and appcache/librarycache
// for the games it has fetched library art for. No network and no login. This is therefore what Steam has shown in the
// library here, not a list from the account: a game never fetched on this machine is missing.
QList<SteamGame> steamLibrary(const GamePaths &paths);

// The games in one appinfo.vdf (format 28 or 29) among `wanted` appids: name, type, icon hash and oslist.
struct SteamAppInfo {
    QString name, type, icon, oslist;
};
QHash<QString, SteamAppInfo> parseSteamAppInfo(const QByteArray &data, const QSet<QString> &wanted);
} // namespace Wrangler

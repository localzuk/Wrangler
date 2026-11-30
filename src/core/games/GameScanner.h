// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

namespace Wrangler
{
// A node of Valve's KeyValues text format (appmanifest_*.acf, libraryfolders.vdf): a value, or named children.
struct VdfNode {
    QString value;
    QList<QPair<QString, VdfNode>> kids;
    const VdfNode *child(const QString &key) const;
    QString text(const QString &key) const; // the child's value, or empty
};
// A malformed file gives an empty node rather than an error: game lists are best-effort.
VdfNode parseVdf(const QByteArray &data);

// One installed game, or one runtime or tool a launcher keeps for running games (Proton, Wine builds, DXVK...).
struct GameEntry {
    QString launcher; // steam | lutris | heroic | curseforge | prism | bottles | itch
    QString id;       // the launcher's own id (Steam appid, Lutris game id, Heroic app name)
    QString title;
    QString detail;   // what it runs on: the Lutris runner, the Heroic store, "Proton"...
    QString path;     // where it is on disk, when known
    QString icon;     // a picture file the launcher already has on disk, or empty
    qint64 size = -1; // bytes on disk; -1 until measured or when unknown
    int inside = 0;   // how many other entries are installed inside this one's folder (their size is not counted here)
    qint64 updateBytes =
        -1;                // Steam says an update is waiting: how much is still to download (0 if unknown); -1 if none
    bool measured = false; // size was measured from disk, not read from the launcher
    bool runtime = false;
    bool flatpak = false; // the launcher is the Flatpak one
    bool snap = false;    // the launcher is the Snap one (Steam only)
    // For ProtonDB: the game's Steam app id when it is known for sure, and how ("steam": it is a Steam game; "umu":
    // Heroic's copy of the umu database maps the store's id to it; "name": exactly one game in the Steam library has
    // the same name). Empty otherwise.
    QString steamAppId;
    QString steamAppIdFrom;
    // How it runs here: "linux" (a native build), "windows" (through Wine or Proton), or "" when nothing says.
    QString platform;
};

struct GamePaths {
    QString home;
    QString dataHome;         // XDG_DATA_HOME; empty means ~/.local/share
    QString configHome;       // XDG_CONFIG_HOME; empty means ~/.config
    QStringList extraFolders; // launcher folders the user added in Settings, whatever the launcher or place
    static GamePaths system();
    QString data() const { return dataHome.isEmpty() ? home + QStringLiteral("/.local/share") : dataHome; }
    QString config() const { return configHome.isEmpty() ? home + QStringLiteral("/.config") : configHome; }
};

// What a folder the user added holds, by what is in it: "steam" (a Steam folder or library: it has steamapps),
// "lutris" (it has pga.db), "heroic" (a Heroic config folder), "curseforge" (the folder with minecraft/Instances),
// "prism" (Prism Launcher's data folder), "bottles" (Bottles' data folder), "itch" (itch's settings folder), or ""
// when it is none of those.
QString classifyLauncherFolder(const QString &path);

// Reads what the launchers say is installed. Reads files only: nothing is run and nothing is changed. Sizes the
// launchers do not record are left at -1; measureSizes() fills them in (it walks directories, so run it off the
// main thread).
QList<GameEntry> scanGames(const GamePaths &paths);
void measureSizes(QList<GameEntry> &entries);
qint64 directorySize(const QString &path);

// The Steam folders on this machine (canonical paths, each once), and which copy of Steam owns each.
struct SteamRoot {
    QString dir;
    bool flatpak = false;
    bool snap = false;
};
QList<SteamRoot> steamRoots(const GamePaths &paths);
// The small icon (or other art) Steam has cached for a game under that folder; empty if none.
QString steamIcon(const QString &root, const QString &appid);

// Only Steam's side of scanGames(): fast (it reads small manifest files), for the Updates page. Entries whose
// updateBytes is not -1 are the ones Steam has recorded an update for.
QList<GameEntry> scanSteamGames(const GamePaths &paths);

// Steam's config.vdf: which games the user told to run with a compatibility tool (appid -> tool name, e.g.
// "proton_experimental"). Entries with an empty name mean "Steam's default" and are left out.
QHash<QString, QString> steamCompatToolMapping(const QByteArray &configVdf);
// "linux" when Steam's oslist names Linux and no compatibility tool is forced; "windows" when a tool is forced or the
// oslist names other systems only; "" when the oslist is unknown.
QString steamPlatform(const QString &oslist, bool compatToolForced);
// "umu-1091500" -> "1091500". The umu database uses the Steam app id as the umu id when the game is on Steam; any other
// form (umu-starcitizen, a store's own id) gives "".
QString steamAppIdFromUmu(const QString &umuId);
// Gives games from other launchers the Steam app id of the one game in `steamGames` (appid, name) with the same name,
// ignoring case, spaces and punctuation. Games already known, native ones, runtimes and names matching several Steam
// games are left alone: a rating is only shown when the match is certain.
void matchSteamAppIds(QList<GameEntry> &entries, const QList<QPair<QString, QString>> &steamGames);

// "34.85 GiB" and the like, as Heroic writes them; -1 when it is not a size.
qint64 parseHumanSize(const QString &text);
} // namespace Wrangler

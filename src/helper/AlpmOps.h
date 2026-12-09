// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>

namespace Wrangler::Alpm
{
// Everything that changes the pacman database. This code runs as root inside the KAuth helper, so it is small,
// validates every input and never does more than it was asked: no cascades, no recursion, no HoldPkg removals.
// A sync repository as pacman.conf describes it.
struct RepoSpec {
    QString name;
    QStringList servers;
    int sigLevel = -1; // libalpm bit set; -1: libalpm's default
};

struct Context {
    QString root = QStringLiteral("/");
    QString dbPath = QStringLiteral("/var/lib/pacman");
    QString logFile = QStringLiteral("/var/log/pacman.log");
    QString cacheDir = QStringLiteral("/var/cache/pacman/pkg");
    QString confFile = QStringLiteral("/etc/pacman.conf");
    // Repositories and options for syncing/installing. Empty `repos` means "read them from pacman.conf with
    // pacman-conf" (see loadFromPacmanConf); tests fill them in directly with file:// repositories.
    QList<RepoSpec> repos;
    QStringList architectures;
    QStringList ignorePkgs;
    QString gpgDir;
    int localFileSigLevel = -1;
    int remoteFileSigLevel = -1;
    std::function<void(const QString &)> log;
    std::function<void(int)> progress;
    // What is happening now, for a progress page: see Job::reportStatus for the keys. Called often; the receiver
    // should be cheap.
    std::function<void(const QVariantMap &)> status;
};

struct Result {
    bool ok = false;
    bool busy = false; // another package manager holds the database lock
    QString error;
    QStringList affected;
    QStringList installedTargets; // installPackages: the targets that are installed now (all of them when ok)
    QStringList setAside;         // installPackages: "old path -> where it was moved", for every file set aside
};

// A real package name: letters, digits and @ . _ + -, not starting with - or .
bool validPackageName(const QString &name);
QString lockFilePath(const Context &ctx);
bool lockHeld(const Context &ctx);
// Names of running package managers (pacman, paru, yay, pamac...), for the "waiting for ..." message.
QStringList runningPackageManagers();
QStringList holdPackages(const Context &ctx);

// Removes exactly `names`. Fails, changing nothing, if the transaction would remove anything else,
// break a dependency, or touch a HoldPkg. `nosave` also deletes modified config files (pacman -n).
Result removePackages(const Context &ctx, const QStringList &names, bool nosave);
// pacman -D --asexplicit / --asdeps
Result setReason(const Context &ctx, const QStringList &names, bool explicitReason);

struct CacheFile {
    QString path;
    QString packageName;
    QString version;
    qint64 size = 0;
    bool installed = false; // this exact version is the installed one
    bool packageInstalled = false;
};
QList<CacheFile> cacheFiles(const Context &ctx);
// Every path a package owns that starts with one of `prefixes` (written like "opt/"), as absolute paths without a
// trailing slash. Reads the local database's file lists, so it needs no root.
QSet<QString> ownedPaths(const QString &dbPath, const QStringList &prefixes);
// Deletes hand-installed things: each path must be directly in /opt, or in /usr/local (not a standard folder
// itself), must not be owned by a package and must not be reached through a symlink. Symlinks are removed, never
// followed. `root` is "/" on a real system.
Result removeUnmanaged(const Context &ctx, const QStringList &paths);
// What cleaning would delete: all but the newest `keep` versions of each package, and optionally every
// version of packages that are no longer installed.
QList<CacheFile> cacheCleanPlan(const Context &ctx, int keep, bool removeUninstalled);
// Deletes the listed files (and their .sig). Only package files inside ctx.cacheDir are accepted.
Result removeCacheFiles(const Context &ctx, const QStringList &files);

// Fills repos, architectures, ignore lists, GPG dir and signature levels from `pacman-conf`, which applies
// pacman's own parsing (Include, mirrorlists, SigLevel inheritance). Returns false if pacman-conf is unusable.
bool loadFromPacmanConf(Context &ctx);

struct PackageChange {
    QString name;
    QString version;
    QString oldVersion; // set for upgrades
    QString repo;
    qint64 downloadSize = 0; // 0 when already in the cache
    qint64 installedSize = 0;
    qint64 oldInstalledSize = 0;
    QStringList needs;          // other packages in this plan that this one depends on
    QStringList needsInstalled; // already-installed packages it depends on (a few; for the plan graph)
};

struct Plan {
    bool ok = false;
    QString error;
    QList<PackageChange> install; // new packages: the targets and the dependencies they pull in
    QList<PackageChange> upgrade; // packages upgraded along the way
    QStringList remove;           // packages replaced or removed because of conflicts
    // Installed packages a new one takes over: it provides or replaces them, or conflicts with them (by name, whatever
    // version its rule names), yet pacman would not remove them by itself, so the transaction stops on their files or
    // on the conflict. Removing them in the same transaction was tried while planning and resolves; they are only
    // removed if the user agrees (InstallOptions::takeOver). Not part of `remove` or names().
    struct Takeover {
        QString package; // installed now, would be removed
        QString by;      // the new package that takes over from it
    };
    QList<Takeover> takeovers;
    bool systemUpgrade = false; // the plan includes a full system upgrade (see SystemUpgrade::Yes)
    qint64 downloadBytes = 0;
    qint64 installDeltaBytes = 0; // disk space change: new minus old minus removed
    QStringList warnings;         // e.g. a provider was chosen automatically
    QStringList heldBack;         // newer versions exist but IgnorePkg keeps them back: a partial-upgrade risk
    bool rebootAdvised = false;   // kernel, systemd, glibc or a driver is being upgraded
    QStringList names() const;    // everything that will be installed or upgraded
};

enum class SystemUpgrade { No, Yes };

// What installing `targets` would do, computed by libalpm itself with the same resolver `pacman -S` uses, without
// taking the database lock or changing anything. With SystemUpgrade::Yes the plan starts from a full upgrade of
// whatever is out of date, which is what Arch requires whenever the sync databases are newer than the system.
Plan planInstall(const Context &ctx, const QStringList &targets, SystemUpgrade upgrade);

// What a full system upgrade would do right now with the package databases as they are. Same as planInstall with no
// targets: one resolver, one answer.
Plan planUpgrade(const Context &ctx);
// Upgrades the whole system (never part of it). `expected` is the list of package names the user saw; `takeOver`
// the installed packages they agreed may be removed because a new one takes over from them (Plan::takeovers).
Result upgradeSystem(const Context &ctx, const QStringList &expected, const QStringList &takeOver = {});

// A file a package would install that is already there and that no installed package owns: put there by hand, or by
// the instructions of some other copy of the app. pacman refuses to write over it ("exists in filesystem").
struct FileInTheWay {
    QString package; // the package that would install it
    QString path;    // absolute, as on the live system ("/usr/lib/udev/rules.d/60-openrgb.rules")
    qint64 size = 0;
    QDateTime modified;
};
struct FilesCheck {
    bool checked = false; // false: pacman's file lists (pacman -Fy) are not there, so nothing could be looked at
    QList<FileInTheWay> files;
};
// Read-only: which files of `packages` (names in the sync repositories) are in the way on this system. Needs the sync
// file lists; without them `checked` is false and the clash can only show up when pacman tries.
FilesCheck filesInTheWay(const Context &ctx, const QStringList &packages);

struct InstallOptions {
    // Files the user agreed to have moved out of the way. Only paths pacman itself reports as "exists in filesystem"
    // for this transaction, and that no package owns, are ever moved; they go under
    // <root>/var/lib/wrangler/set-aside/<time>/ with their full path, and come back if the install then fails.
    QStringList setAside;
    // When the targets cannot go in together, try each one on its own (each with the same system upgrade), so one
    // that cannot be installed does not hold back the others. Each must still fit inside `expected`.
    bool oneByOne = false;
    // Installed packages the user agreed may be removed in the same transaction because a new package takes over from
    // them (Plan::takeovers). Re-checked here: each must still be named by a package going in (provides, replaces or
    // conflicts), must not be a HoldPkg, and the transaction must remove exactly these and nothing else.
    QStringList takeOver;
};

// Installs `targets` (always together with the system upgrade, never as a partial upgrade). `expected` is the list
// of package names the user saw in the preview: if the recomputed plan differs, or there is no list, nothing is
// changed.
Result installPackages(const Context &ctx, const QStringList &targets, const QStringList &expected,
                       const InstallOptions &options = {});
// Where installPackages puts files it sets aside, below `root`.
QString setAsideFolder(const Context &ctx);

// Brings a private copy of the package lists up to date without root, like `checkupdates`: `dir` holds its own sync
// folder and a link to the real installed-package database. Unverified, so only for deciding what to list.
Result refreshPrivateCopy(const Context &ctx, const QString &dir);
// What a full upgrade would do against that private copy.
Plan planUpgradeIn(const Context &ctx, const QString &dir);

// Downloads fresh sync databases (pacman -Sy). Safe on its own only because installPackages always upgrades too.
Result refreshDatabases(const Context &ctx);

// Read-only questions about the local system, for the AUR review and update checks.
enum class DepState { Installed, InRepo, Missing };
DepState dependencyState(const Context &ctx, const QString &dependency); // "zlib>=1.2" style
bool isInstalled(const Context &ctx, const QString &name);
struct InstalledPackage {
    QString name;
    QString version;
};
// Installed packages that are in none of the sync repositories: built locally or from the AUR.
QList<InstalledPackage> foreignPackages(const Context &ctx);
int versionCompare(const QString &a, const QString &b); // like vercmp(8): <0, 0, >0

// The text of pacman.conf with its [multilib] section switched on: only "#[multilib]" and the "#Include" line that
// belongs to it are uncommented ([multilib-testing] and everything else is left alone). `already` is set when it was
// on, `changed` when something was uncommented; if neither, the text comes back as it was.
QString enableMultilibText(const QString &conf, bool *already, bool *changed);
} // namespace Wrangler::Alpm

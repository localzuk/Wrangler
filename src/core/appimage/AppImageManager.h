// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImageInfo.h"
#include "appimage/AppImagePaths.h"

#include <QList>
#include <QStringList>
#include <functional>

namespace Wrangler
{
struct OpResult {
    bool ok = false;
    QString message;
    QString path;
    QStringList details;
};

struct ImportResult {
    enum Status { Imported, AlreadyInLibrary, Failed };
    Status status = Failed;
    QString path; // where it lives now (Imported) or the existing copy (AlreadyInLibrary)
    QString error;
};

struct AppSettings {
    QString args;
    QStringList env; // KEY=VALUE
    bool firejail = false;
};

struct IntegrationState {
    bool inMenu = false;
    bool hasShortcut = false;
    bool autostart = false;
    bool executable = false;
    QString id;
    bool operator==(const IntegrationState &) const = default;
};

// What switching the library to another folder would involve.
struct LibraryMovePlan {
    bool ok = false;
    QString error;
    QString folder;         // the new library, cleaned
    QStringList files;      // AppImages in the current library that could be moved (file names)
    qint64 bytes = 0;       // their total size
    bool sameVolume = true; // false: moving means copying every byte first
    QStringList clashes;    // names that already exist in the new folder; those would be renamed
};

struct RelatedDir {
    QString path;
    qint64 size = 0;
    QString reason;
};

struct RemovalPlan {
    QString path;
    QStringList files;         // removed together with the app: image, launchers, icons, kept old versions
    QList<RelatedDir> related; // settings folders that *look* related; only removed when the user ticks them
};

struct HealthIssue {
    enum Kind { BrokenLauncher, NotExecutable };
    Kind kind = BrokenLauncher;
    QString path; // the launcher or the AppImage
    QString message;
    bool managed = true; // created by Wrangler (otherwise somebody else's launcher)
};

// Everything the AppImage manager does to the user's files. All locations come from AppImagePaths.
// Nothing here ever executes an AppImage.
class AppImageManager
{
  public:
    explicit AppImageManager(const AppImagePaths &paths);
    const AppImagePaths &paths() const { return m_paths; }

    static QString slug(const QString &name);
    static QString execQuote(const QString &arg); // quoting for a desktop-entry Exec line

    // --- import ---
    bool isAppImage(const QString &path) const { return appImageType(path) != 0; }
    ImportResult importFile(const QString &source, bool move = true) const;
    // The library copy with identical content, or empty.
    QString identicalInLibrary(const QString &path) const;

    // --- choosing where the library lives ---
    LibraryMovePlan planLibraryMove(const QString &newLibrary) const;
    // Saves `newLibrary` as the library and, if asked, moves the AppImages (and their kept previous versions) there,
    // re-pointing menu entries, shortcuts and autostart. The old folder is still scanned for whatever stays behind.
    // After success the caller applies the saved settings (AppImagePaths::applyConfig) and calls setPaths.
    OpResult changeLibrary(const QString &newLibrary, bool moveExisting,
                           const std::function<void(int done, int total, const QString &name)> &progress = {}) const;
    void setPaths(const AppImagePaths &paths) { m_paths = paths; }

    // --- desktop integration ---
    OpResult addToMenu(const QString &path) const;
    OpResult removeFromMenu(const QString &path) const;
    OpResult setShortcut(const QString &path, bool on) const;
    OpResult setAutostart(const QString &path, bool on) const;
    IntegrationState state(const QString &path) const;
    AppSettings settings(const QString &path) const;
    OpResult setSettings(const QString &path, const AppSettings &settings) const; // rewrites existing launchers
    OpResult runOnce(const QString &path) const;
    void refreshMenu() const;

    // --- removal ---
    RemovalPlan planRemoval(const QString &path) const;
    // Removes plan.files and exactly those `relatedChosen` entries that are part of the plan.
    OpResult remove(const RemovalPlan &plan, const QStringList &relatedChosen) const;

    // --- health ---
    QList<HealthIssue> healthCheck() const;
    OpResult fix(const HealthIssue &issue) const;

    // --- updates (used by AppImageUpdater) ---
    // Replaces `oldPath` with the already-downloaded `newFile` (placed in the library under `newName`),
    // keeping the old one for rollback and re-pointing every launcher.
    OpResult installUpdate(const QString &oldPath, const QString &newFile, const QString &newName, const QString &asset,
                           qint64 size, const QString &tag) const;
    QString previousVersion(const QString &path) const; // path of the kept old copy, or empty
    OpResult rollback(const QString &path) const;
    // What we last installed through an update, for the next check: {asset, size, tag}.
    QStringList installedAsset(const QString &path) const;

    // The id that names this AppImage's launchers, icons and settings group: the one its launchers already use,
    // else a slug of its name that no other AppImage has claimed ("krita", then "krita-2", ...).
    QString idFor(const QString &path) const;

  private:
    struct LauncherData {
        QString name, comment, categories, icon, version;
        bool terminal = false;
    };
    struct Prepared {
        QString id;
        LauncherData data;
        bool ok = false;
    };
    Prepared prepare(const QString &path) const;
    QString uniqueId(const QString &absPath, const QString &name) const;
    bool idTakenByOther(const QString &id, const QString &absPath) const;
    QString installIcon(const QString &id, const AppImageInfo &info) const;
    void removeIcons(const QString &id) const;
    QString launcherFileName(const QString &id) const
    {
        return QStringLiteral("wrangler-appimage-") + id + QStringLiteral(".desktop");
    }
    QString buildLauncher(const QString &path, const QString &id, const LauncherData &d, const AppSettings &s,
                          bool autostart) const;
    bool writeLauncher(const QString &file, const QString &content, bool executable) const;
    QString findManaged(const QString &dir, const QString &path) const; // launcher in `dir` pointing at `path`
    QStringList managedFilesFor(const QString &id) const;
    LauncherData readLauncher(const QString &file) const;
    bool discard(const QString &path) const; // trash or delete according to paths.useTrash
    QString uniqueName(const QString &dir, const QString &name) const;
    OpResult writeAll(const QString &path, const QString &id) const; // rewrite the launchers that exist for `path`
    void removeManaged(const QString &id) const;
    // Launchers that name oldAbs are rewritten to name newAbs (settings carried over under the same id).
    void repoint(const QString &id, const QString &oldAbs, const QString &newAbs) const;

    AppImagePaths m_paths;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"

#include <QList>
#include <QString>

namespace Wrangler
{
struct FlatpakRefId {
    QString kind; // "app" or "runtime"
    QString name;
    QString arch;
    QString branch;
    QString installation; // libflatpak installation id: "system", "user", or an extra system installation
    QString full() const
    {
        return kind + QLatin1Char('/') + name + QLatin1Char('/') + arch + QLatin1Char('/') + branch;
    }
    // The same string FlatpakBackend uses as the item id: "kind/name/arch/branch@installation".
    QString itemId() const { return full() + QLatin1Char('@') + installation; }
    static FlatpakRefId fromItemId(const QString &id);
};

struct UnusedFlatpakRef {
    FlatpakRefId ref;
    QString title;
    qint64 installedSize = 0;
};

namespace FlatpakOps
{
// What `flatpak uninstall --unused` would remove, from libflatpak's own logic. Read-only.
QList<UnusedFlatpakRef> unusedRefs();
// Uninstalls through FlatpakTransaction (system installations authorise through flatpak's polkit helper).
// Blocking; call from a worker thread.
JobOutcome uninstall(const QList<FlatpakRefId> &refs, Job &job);
struct FlatpakOperation {
    QString ref;  // app/org.kde.krita/x86_64/stable
    QString kind; // "app" or "runtime"
    QString type; // "install", "update" or "uninstall"
    qint64 downloadSize = 0;
    qint64 installedSize = 0;
};
struct FlatpakPlan {
    bool ok = false;
    QString error;
    QList<FlatpakOperation> operations; // the exact list the transaction reports before it commits
    qint64 downloadBytes = 0;
    qint64 installDeltaBytes = 0;
    QStringList permissions; // what the sandbox lets the app do, in plain words
    QString metadata;        // the app's metadata keyfile, for FlatpakPermissions::describe
    QStringList warnings;
};
// The operation list FlatpakTransaction computes in its `ready` step (apps, runtimes, extensions, updates),
// without committing anything. `installation` is a libflatpak installation id ("system", "user").
FlatpakPlan planInstall(const QString &installation, const QString &remote, const QString &ref);
// Everything that would be updated right now, across installations, with the transaction's own sizes. Needs the
// remotes' metadata, so it may touch the network; it never changes anything.
struct FlatpakUpdates {
    bool ok = false;
    QString error;
    struct Entry {
        FlatpakOperation op;
        QString installation;
        bool isApp = false;
    };
    QList<Entry> entries;
    qint64 downloadBytes = 0;
};
FlatpakUpdates pendingUpdates();
JobOutcome update(const QList<FlatpakRefId> &refs, Job &job);
QStringList updateCommandLines(const QList<FlatpakRefId> &refs);

// The installation ("system" or "user") that has `remote` configured, or "system".
QString installationForRemote(const QString &remote);
JobOutcome install(const QString &installation, const QString &remote, const QString &ref, Job &job);
QString installCommandLine(const QString &installation, const QString &remote, const QString &ref);
// Plain-language summary of a sandbox's [Context] section (separate from libflatpak so it can be tested).
QStringList describePermissions(const QString &metadata);

// "flatpak uninstall --system -y <ref>" lines, for dry runs and the log.
QStringList commandLines(const QList<FlatpakRefId> &refs);
} // namespace FlatpakOps
} // namespace Wrangler

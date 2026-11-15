// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"

#include <QList>
#include <QString>

namespace Wrangler
{
struct SnapRevision {
    QString name;
    QString revision;
    QString version;
    qint64 size = 0;
    bool active = true;
};

namespace SnapOps
{
// Snap revisions snapd keeps around but no longer uses (what `snap list --all` marks "disabled").
QList<SnapRevision> disabledRevisions(const QString &socketPath);
// Removes a snap (or one old revision) through snapd and follows the change until it ends. Blocking.
// `revision` empty: the snap and all its revisions. `purge` also skips the automatic data snapshot.
JobOutcome remove(const QString &socketPath, const QString &name, const QString &revision, bool purge, Job &job);
QStringList commandLines(const QString &name, const QString &revision, bool purge);

// What installing a snap pulls in, from the store's own answers. snapd also installs a snap's default content
// providers on its own, which the store does not list up front; the plan says so instead of guessing.
struct SnapPart {
    QString name;
    QString kind; // "snap" or "base"
    QString version;
    QString channel;
    qint64 downloadSize = 0;
};
struct SnapPlan {
    bool ok = false;
    QString error;
    QList<SnapPart> parts;
    qint64 downloadBytes = 0;
    QString confinement; // strict, classic, devmode
    QString publisher;
    QStringList warnings;
};
SnapPlan planInstall(const QString &socketPath, const QString &name);

struct SnapUpdate {
    QString name;
    QString version, currentVersion;
    QString revision, currentRevision;
    QString channel;
    qint64 downloadSize = 0;
};
// Snaps with a newer revision in the store than the one installed. Asks snapd, which asks the store.
QList<SnapUpdate> refreshCandidates(const QString &socketPath);
// Refreshes the named snaps (all of them when `names` is empty) and follows the change. Blocking.
JobOutcome refresh(const QString &socketPath, const QStringList &names, Job &job);
QStringList refreshCommandLines(const QStringList &names);
// Installs through snapd and follows the change. `classic` must be true for classic snaps (unsandboxed).
JobOutcome install(const QString &socketPath, const QString &name, const QString &channel, bool classic, Job &job);
QStringList installCommandLines(const QString &name, const QString &channel, bool classic);
} // namespace SnapOps
} // namespace Wrangler

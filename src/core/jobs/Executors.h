// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/flatpak/FlatpakOps.h"
#include "helper/AlpmOps.h"
#include "jobs/Job.h"

namespace Wrangler
{
struct SnapRemoval {
    QString name;
    QString revision; // empty: the whole snap
};

// Turns "remove these" into jobs. The mode decides whether anything real can happen:
//   Real    pacman changes go through the polkit-gated helper, Flatpak through libflatpak, snaps through snapd
//   DryRun  every job only logs the command it would have run
//   Direct  pacman operations run in-process against `alpmContext` (a scratch root in tests); no privileges involved
class Executors
{
  public:
    enum Mode { Real, DryRun, Direct };

    explicit Executors(Mode mode = Real) : m_mode(mode) {}
    void setAlpmContext(const Alpm::Context &ctx) { m_alpm = ctx; }
    void setSnapSocket(const QString &path) { m_snapSocket = path; }
    Mode mode() const { return m_mode; }

    // Installs `targets` together with a full system upgrade (never a partial upgrade). `expected` is the list of
    // package names shown in the preview; the helper refuses to proceed if the real plan differs.
    // The job's resultData() says how it ended: "installed" (the targets that went in) and "setAside" ("path -> where
    // it was moved"). See Alpm::InstallOptions for `options`.
    Job *installPackages(const QStringList &targets, const QStringList &expected,
                         const Alpm::InstallOptions &options = {}) const;
    // Full system upgrade, always whole (pacman has no safe partial upgrade). `expected` is what the preview listed.
    Job *upgradeSystem(const QStringList &expected) const;
    // "Update everything" in one privileged call, so one password covers it: refresh and upgrade the pacman packages
    // (when `expected` is not empty), then update the system-wide Flatpak items `flatpakRefs`
    // ("kind/name/arch/branch").
    // `takeOver`: installed packages the user agreed may be removed because a new one takes over from them.
    Job *updateSystem(const QStringList &expected, const QStringList &flatpakRefs,
                      const QStringList &takeOver = {}) const;
    Job *updateFlatpaks(const QList<FlatpakRefId> &refs) const;
    Job *refreshSnaps(const QStringList &names) const; // empty: all
    Job *refreshDatabases() const;
    Job *installFlatpak(const QString &installation, const QString &remote, const QString &ref) const;
    Job *installSnap(const QString &name, const QString &channel, bool classic) const;
    Job *removePackages(const QStringList &names, bool nosave) const;
    Job *markReason(const QStringList &names, bool explicitReason) const;
    Job *cleanPacmanCache(const QStringList &files) const;
    // Deletes things installed by hand in /opt or /usr/local, through the helper (it re-checks every path).
    Job *removeUnmanaged(const QStringList &paths) const;
    Job *removeFlatpaks(const QList<FlatpakRefId> &refs) const;
    Job *removeSnaps(const QList<SnapRemoval> &snaps) const;
    // Source setup: switch snapd on (socket and /snap link, as root through the helper), and add Flathub to Flatpak.
    Job *setupSnapd() const;
    Job *addFlathubRemote() const;
    // Switches on the [multilib] repository in /etc/pacman.conf (as root, through the helper); Steam needs it.
    Job *enableMultilib() const;
    static QStringList multilibCommands();
    static QStringList snapdSetupCommands();
    static QString flathubRemoteCommand();

    // The equivalent command lines, for previews and the activity log.
    static QStringList commandsForPackages(const QStringList &names, bool nosave);

  private:
    Mode m_mode;
    Alpm::Context m_alpm;
    QString m_snapSocket = QStringLiteral("/run/snapd.socket");
};
} // namespace Wrangler

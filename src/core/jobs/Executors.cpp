// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jobs/Executors.h"

#include "backends/snap/SnapOps.h"
#include "helper/FlatpakSystem.h"
#include "jobs/KAuthJob.h"

#include <QProcess>

namespace Wrangler
{
namespace
{
JobOutcome toOutcome(const Alpm::Result &r, const QString &doneText)
{
    return r.ok ? JobOutcome{true, doneText} : JobOutcome{false, r.error};
}

Alpm::Context withCallbacks(Alpm::Context ctx, Job &job)
{
    ctx.log = [&job](const QString &l) { job.log(l); };
    ctx.progress = [&job](int p) { job.reportProgress(p); };
    ctx.status = [&job](const QVariantMap &s) { job.reportStatus(s); };
    return ctx;
}
} // namespace

QStringList Executors::commandsForPackages(const QStringList &names, bool nosave)
{
    return {QStringLiteral("pacman -R%1 -- %2")
                .arg(nosave ? QStringLiteral("n") : QString(), names.join(QLatin1Char(' ')))};
}

Job *Executors::installPackages(const QStringList &targets, const QStringList &expected,
                                const Alpm::InstallOptions &options) const
{
    switch (m_mode) {
    case DryRun: {
        QStringList cmds;
        for (const QString &p : options.setAside) {
            cmds << QStringLiteral("mv -- %1 %2/<time>%1   # only if pacman finds it in the way")
                        .arg(p, QStringLiteral("/var/lib/wrangler/set-aside"));
        }
        cmds << QStringLiteral("pacman -Syu --needed -- %1").arg(targets.join(QLatin1Char(' ')));
        return new DryRunJob(cmds);
    }
    case Direct:
        return new FunctionJob([ctx = m_alpm, targets, expected, options](Job &job) {
            const Alpm::Result r = Alpm::installPackages(withCallbacks(ctx, job), targets, expected, options);
            JobOutcome out = toOutcome(r, QObject::tr("Installed %1").arg(targets.join(QStringLiteral(", "))));
            out.data = {{QStringLiteral("installed"), r.installedTargets}, {QStringLiteral("setAside"), r.setAside}};
            return out;
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.install"),
                        {{QStringLiteral("packages"), targets},
                         {QStringLiteral("expected"), expected},
                         {QStringLiteral("setaside"), options.setAside},
                         {QStringLiteral("onebyone"), options.oneByOne}});
}

Job *Executors::upgradeSystem(const QStringList &expected) const
{
    switch (m_mode) {
    case DryRun:
        return new DryRunJob({QStringLiteral("pacman -Syu")});
    case Direct:
        return new FunctionJob([ctx = m_alpm, expected](Job &job) {
            return toOutcome(Alpm::upgradeSystem(withCallbacks(ctx, job), expected),
                             QObject::tr("The system was updated"));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.upgrade"), {{QStringLiteral("expected"), expected}});
}

Job *Executors::updateSystem(const QStringList &expected, const QStringList &flatpakRefs,
                             const QStringList &takeOver) const
{
    switch (m_mode) {
    case DryRun: {
        QStringList cmds;
        if (!expected.isEmpty()) {
            cmds << QStringLiteral("pacman -Sy");
            if (!takeOver.isEmpty()) {
                cmds << QStringLiteral("pacman -Rdd %1   # in the same transaction as the upgrade")
                            .arg(takeOver.join(QLatin1Char(' ')));
            }
            cmds << QStringLiteral("pacman -Su");
        }
        if (!flatpakRefs.isEmpty()) {
            cmds << QStringLiteral("flatpak update --system -y %1").arg(flatpakRefs.join(QLatin1Char(' ')));
        }
        return new DryRunJob(cmds);
    }
    case Direct:
        return new FunctionJob([ctx = m_alpm, expected, flatpakRefs, takeOver](Job &job) {
            const Alpm::Context c = withCallbacks(ctx, job);
            if (!expected.isEmpty()) {
                const Alpm::Result refreshed = Alpm::refreshDatabases(c);
                if (!refreshed.ok) {
                    return toOutcome(refreshed, QString());
                }
                const Alpm::Result upgraded = Alpm::upgradeSystem(c, expected, takeOver);
                if (!upgraded.ok || flatpakRefs.isEmpty()) {
                    return toOutcome(upgraded, QObject::tr("The system was updated"));
                }
            }
            return toOutcome(Alpm::updateSystemFlatpaks(c, flatpakRefs), QObject::tr("Everything was updated"));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.updatesystem"),
                        {{QStringLiteral("expected"), expected},
                         {QStringLiteral("flatpak"), flatpakRefs},
                         {QStringLiteral("takeover"), takeOver}});
}

Job *Executors::updateFlatpaks(const QList<FlatpakRefId> &refs) const
{
    if (m_mode == DryRun) {
        return new DryRunJob(FlatpakOps::updateCommandLines(refs));
    }
    return new FunctionJob([refs](Job &job) { return FlatpakOps::update(refs, job); });
}

Job *Executors::refreshSnaps(const QStringList &names) const
{
    if (m_mode == DryRun) {
        return new DryRunJob(SnapOps::refreshCommandLines(names));
    }
    return new FunctionJob([names, socket = m_snapSocket](Job &job) { return SnapOps::refresh(socket, names, job); });
}

Job *Executors::refreshDatabases() const
{
    switch (m_mode) {
    case DryRun:
        return new DryRunJob({QStringLiteral("pacman -Sy")});
    case Direct:
        return new FunctionJob([ctx = m_alpm](Job &job) {
            return toOutcome(Alpm::refreshDatabases(withCallbacks(ctx, job)),
                             QObject::tr("Package databases refreshed"));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.refresh"), {});
}

Job *Executors::installFlatpak(const QString &installation, const QString &remote, const QString &ref) const
{
    if (m_mode == DryRun) {
        return new DryRunJob({FlatpakOps::installCommandLine(installation, remote, ref)});
    }
    return new FunctionJob([=](Job &job) { return FlatpakOps::install(installation, remote, ref, job); });
}

Job *Executors::installSnap(const QString &name, const QString &channel, bool classic) const
{
    if (m_mode == DryRun) {
        return new DryRunJob(SnapOps::installCommandLines(name, channel, classic));
    }
    return new FunctionJob(
        [=, socket = m_snapSocket](Job &job) { return SnapOps::install(socket, name, channel, classic, job); });
}

QStringList Executors::snapdSetupCommands()
{
    return {QStringLiteral("systemctl enable --now snapd.socket"),
            QStringLiteral("ln -s /var/lib/snapd/snap /snap   (if /snap does not exist)")};
}

QString Executors::flathubRemoteCommand()
{
    return QStringLiteral("flatpak remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo");
}

Job *Executors::setupSnapd() const
{
    if (m_mode != Real) {
        return new DryRunJob(snapdSetupCommands());
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.setupsnapd"), {});
}

QStringList Executors::multilibCommands()
{
    return {QStringLiteral(
        "sed -i '/^#\\[multilib\\]/,+1 s/^#//' /etc/pacman.conf   (a copy is kept as pacman.conf.wrangler-bak)")};
}

Job *Executors::enableMultilib() const
{
    if (m_mode != Real) {
        return new DryRunJob(multilibCommands());
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.enablemultilib"), {});
}

Job *Executors::addFlathubRemote() const
{
    if (m_mode != Real) {
        return new DryRunJob({flathubRemoteCommand()});
    }
    return new FunctionJob([](Job &job) {
        // Flatpak asks polkit itself for permission to change the system-wide remotes.
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        job.setCancelHandler([&p] { p.kill(); });
        p.start(QStringLiteral("flatpak"),
                {QStringLiteral("remote-add"), QStringLiteral("--if-not-exists"), QStringLiteral("flathub"),
                 QStringLiteral("https://dl.flathub.org/repo/flathub.flatpakrepo")});
        if (!p.waitForStarted(5000)) {
            job.setCancelHandler({});
            return JobOutcome{false, QObject::tr("Could not run flatpak")};
        }
        while (!p.waitForFinished(300)) {
            const QString out = QString::fromUtf8(p.readAll()).trimmed();
            if (!out.isEmpty()) {
                job.log(out);
            }
        }
        const QString out = QString::fromUtf8(p.readAll()).trimmed();
        if (!out.isEmpty()) {
            job.log(out);
        }
        job.setCancelHandler({});
        return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0
                   ? JobOutcome{true, QObject::tr("Flathub added")}
                   : JobOutcome{false, QObject::tr("flatpak could not add Flathub (exit code %1)").arg(p.exitCode())};
    });
}

Job *Executors::removePackages(const QStringList &names, bool nosave) const
{
    switch (m_mode) {
    case DryRun:
        return new DryRunJob(commandsForPackages(names, nosave));
    case Direct:
        return new FunctionJob([ctx = m_alpm, names, nosave](Job &job) {
            return toOutcome(Alpm::removePackages(withCallbacks(ctx, job), names, nosave),
                             QObject::tr("Removed %1 packages").arg(names.size()));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.remove"),
                        {{QStringLiteral("packages"), names}, {QStringLiteral("nosave"), nosave}});
}

Job *Executors::markReason(const QStringList &names, bool explicitReason) const
{
    switch (m_mode) {
    case DryRun:
        return new DryRunJob({QStringLiteral("pacman -D --%1 -- %2")
                                  .arg(explicitReason ? QStringLiteral("asexplicit") : QStringLiteral("asdeps"),
                                       names.join(QLatin1Char(' ')))});
    case Direct:
        return new FunctionJob([ctx = m_alpm, names, explicitReason](Job &job) {
            return toOutcome(Alpm::setReason(withCallbacks(ctx, job), names, explicitReason),
                             QObject::tr("Updated %1 packages").arg(names.size()));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.markreason"),
                        {{QStringLiteral("packages"), names}, {QStringLiteral("explicit"), explicitReason}});
}

Job *Executors::cleanPacmanCache(const QStringList &files) const
{
    switch (m_mode) {
    case DryRun: {
        QStringList cmds;
        for (qsizetype i = 0; i < files.size() && i < 20; ++i) {
            cmds << QStringLiteral("rm -- %1").arg(files.at(i));
        }
        if (files.size() > 20) {
            cmds << QStringLiteral("… and %1 more files").arg(files.size() - 20);
        }
        return new DryRunJob(cmds);
    }
    case Direct:
        return new FunctionJob([ctx = m_alpm, files](Job &job) {
            return toOutcome(Alpm::removeCacheFiles(withCallbacks(ctx, job), files),
                             QObject::tr("Deleted %1 cached packages").arg(files.size()));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.cleancache"), {{QStringLiteral("files"), files}});
}

Job *Executors::removeUnmanaged(const QStringList &paths) const
{
    switch (m_mode) {
    case DryRun: {
        QStringList cmds;
        for (const QString &p : paths) {
            cmds << QStringLiteral("rm -rf -- %1").arg(p);
        }
        return new DryRunJob(cmds);
    }
    case Direct:
        return new FunctionJob([ctx = m_alpm, paths](Job &job) {
            return toOutcome(Alpm::removeUnmanaged(withCallbacks(ctx, job), paths),
                             QObject::tr("Removed %n item(s)", nullptr, int(paths.size())));
        });
    case Real:
        break;
    }
    return new KAuthJob(QStringLiteral("net.tonyayre.wrangler.alpm.removeunmanaged"),
                        {{QStringLiteral("paths"), paths}});
}

Job *Executors::removeFlatpaks(const QList<FlatpakRefId> &refs) const
{
    if (m_mode == DryRun) {
        return new DryRunJob(FlatpakOps::commandLines(refs));
    }
    return new FunctionJob([refs](Job &job) { return FlatpakOps::uninstall(refs, job); });
}

Job *Executors::removeSnaps(const QList<SnapRemoval> &snaps) const
{
    if (m_mode == DryRun) {
        QStringList cmds;
        for (const SnapRemoval &s : snaps) {
            cmds << SnapOps::commandLines(s.name, s.revision, false);
        }
        return new DryRunJob(cmds);
    }
    return new FunctionJob([snaps, socket = m_snapSocket](Job &job) {
        JobOutcome last{true, QObject::tr("Removed %1 snaps").arg(snaps.size())};
        int done = 0;
        for (const SnapRemoval &s : snaps) {
            if (job.cancelRequested()) {
                return JobOutcome{false, QObject::tr("Cancelled")};
            }
            const JobOutcome o = SnapOps::remove(socket, s.name, s.revision, false, job);
            if (!o.ok) {
                return o; // stop at the first failure; later snaps may depend on this one
            }
            job.reportProgress(++done * 100 / int(snaps.size()));
        }
        return last;
    });
}
} // namespace Wrangler

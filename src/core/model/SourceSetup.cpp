// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceSetup.h"

#include "aur/AurInstall.h"
#include "jobs/KAuthJob.h"

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace Wrangler
{
namespace
{
const QStringList &allIds()
{
    static const QStringList ids{QStringLiteral("flatpak"), QStringLiteral("snap"), QStringLiteral("aur"),
                                 QStringLiteral("appimage")};
    return ids;
}

bool fuse2Present(const std::function<bool(const QString &)> &exists)
{
    return exists(QStringLiteral("/usr/lib/libfuse.so.2")) || exists(QStringLiteral("/usr/lib64/libfuse.so.2")) ||
           exists(QStringLiteral("/usr/lib/x86_64-linux-gnu/libfuse.so.2"));
}
} // namespace

SourceSetup::Probe SourceSetup::Probe::system()
{
    Probe p;
    p.hasExecutable = [](const QString &n) { return !QStandardPaths::findExecutable(n).isEmpty(); };
    p.pathExists = [](const QString &path) { return QFileInfo::exists(path) || QFileInfo(path).isSymLink(); };
    p.flathubConfigured = [] {
        if (QStandardPaths::findExecutable(QStringLiteral("flatpak")).isEmpty()) {
            return false;
        }
        QProcess proc;
        proc.start(QStringLiteral("flatpak"), {QStringLiteral("remotes"), QStringLiteral("--columns=name")});
        if (!proc.waitForFinished(8000)) {
            proc.kill();
            return false;
        }
        const QStringList names = QString::fromUtf8(proc.readAllStandardOutput()).split(QLatin1Char('\n'));
        for (const QString &n : names) {
            if (n.trimmed().compare(QLatin1String("flathub"), Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    };
    p.packageInstalled = [](const QString &name) {
        Alpm::Context ctx;
        Alpm::loadFromPacmanConf(ctx);
        return Alpm::isInstalled(ctx, name);
    };
    p.inRepo = [](const QString &name) {
        Alpm::Context ctx;
        return Alpm::loadFromPacmanConf(ctx) && Alpm::dependencyState(ctx, name) != Alpm::DepState::Missing;
    };
    p.plan = [](const QStringList &targets) {
        Alpm::Context ctx;
        if (!Alpm::loadFromPacmanConf(ctx)) {
            Alpm::Plan bad;
            bad.error = QObject::tr("pacman's configuration could not be read");
            return bad;
        }
        return Alpm::planInstall(ctx, targets, Alpm::SystemUpgrade::Yes);
    };
    p.aurHelper = [] { return detectAurHelper(); };
    return p;
}

SourceSetup::SourceSetup(JobQueue *queue, const Executors &exec, Preferences *prefs, Probe probe, QObject *parent)
    : QObject(parent), m_queue(queue), m_exec(exec), m_prefs(prefs), m_probe(std::move(probe))
{
    connect(m_queue, &JobQueue::jobFinished, this, [this](int id, bool ok, const QString &, const QString &) {
        const QString source = m_pending.take(id);
        if (source.isEmpty()) {
            return;
        }
        if (ok && m_prefs) {
            // Switch the source on in Wrangler too, so its apps show up without a visit to Settings.
            if (source == QLatin1String("aur")) {
                m_prefs->setIncludeAur(true);
            } else {
                const QString name = source == QLatin1String("flatpak") ? QStringLiteral("Flatpak")
                                     : source == QLatin1String("snap")  ? QStringLiteral("Snap")
                                                                        : QStringLiteral("AppImage");
                QStringList enabled = m_prefs->enabledSources();
                if (!enabled.contains(name)) {
                    enabled << name;
                    m_prefs->setEnabledSources(enabled);
                }
            }
        }
        Q_EMIT sourcesChanged();
        Q_EMIT setupFinished(source, ok);
    });
}

QString SourceSetup::nameOf(const QString &id)
{
    if (id == QLatin1String("flatpak")) {
        return tr("Flatpak");
    }
    if (id == QLatin1String("snap")) {
        return tr("Snap");
    }
    if (id == QLatin1String("aur")) {
        return tr("AUR (Arch User Repository)");
    }
    return tr("AppImage");
}

SourceSetup::Setup SourceSetup::build(const QString &id, bool withPlan) const
{
    Setup s;
    s.id = id;
    s.name = nameOf(id);
    QStringList pacmanTargets;
    QStringList pacmanWhy;

    auto addPackages = [&](const QStringList &targets, const QString &title, const QString &detail) {
        pacmanTargets = targets;
        pacmanWhy << detail;
        Q_UNUSED(title)
    };

    if (id == QLatin1String("flatpak")) {
        const bool haveTool = m_probe.hasExecutable(QStringLiteral("flatpak"));
        if (!haveTool) {
            addPackages({QStringLiteral("flatpak")}, tr("Install Flatpak"),
                        tr("Installs the flatpak package from your configured repositories."));
        }
        if (haveTool && m_probe.flathubConfigured()) {
            s.state = QStringLiteral("ready");
            return s;
        }
    } else if (id == QLatin1String("snap")) {
        const bool haveTool = m_probe.hasExecutable(QStringLiteral("snap"));
        const bool serviceOk =
            m_probe.pathExists(QStringLiteral("/run/snapd.socket")) && m_probe.pathExists(QStringLiteral("/snap"));
        if (haveTool && serviceOk) {
            s.state = QStringLiteral("ready");
            return s;
        }
        if (!haveTool) {
            // snapd is not in Arch's own repositories (it is an AUR package); some distributions do ship it.
            if (m_probe.inRepo(QStringLiteral("snapd"))) {
                addPackages({QStringLiteral("snapd")}, tr("Install snapd"),
                            tr("Installs the snapd package from your configured repositories."));
            } else {
                s.state = m_probe.aurHelper().isEmpty() ? QStringLiteral("needsAurSetup") : QStringLiteral("needsAur");
                return s;
            }
        }
    } else if (id == QLatin1String("aur")) {
        QStringList need;
        for (const QString &p : {QStringLiteral("git"), QStringLiteral("base-devel")}) {
            if (!m_probe.packageInstalled(p)) {
                need << p;
            }
        }
        const bool haveHelper = !m_probe.aurHelper().isEmpty();
        if (!haveHelper) {
            QStringList withHelper = need;
            withHelper << QStringLiteral("paru");
            if (m_probe.inRepo(QStringLiteral("paru"))) {
                need = withHelper;
            } else {
                s.state = QStringLiteral("manual");
                s.notes << tr("paru is not in your configured repositories, so it has to be built by hand once. "
                              "From a terminal: git clone https://aur.archlinux.org/paru-bin.git && cd paru-bin && "
                              "makepkg -si. Read the recipe first. Wrangler then finds it by itself.");
                if (!need.isEmpty()) {
                    // Still worth offering the build tools.
                    pacmanTargets = need;
                }
                return s;
            }
        }
        if (haveHelper && need.isEmpty()) {
            s.state = QStringLiteral("ready");
            return s;
        }
        if (!need.isEmpty()) {
            addPackages(need, tr("Install the AUR build tools"),
                        tr("Installs %1 from your configured repositories.").arg(need.join(QStringLiteral(", "))));
        }
    } else if (id == QLatin1String("appimage")) {
        if (fuse2Present(m_probe.pathExists)) {
            s.state = QStringLiteral("ready");
            return s;
        }
        addPackages({QStringLiteral("fuse2")}, tr("Install FUSE 2"),
                    tr("AppImages need the old FUSE 2 library to start. Installs the fuse2 package."));
    } else {
        s.error = tr("Unknown source");
        return s;
    }

    if (!pacmanTargets.isEmpty()) {
        Alpm::Plan plan;
        if (withPlan) {
            plan = m_probe.plan(pacmanTargets);
        } else {
            plan.ok = true; // the overview only needs to know that something is to be installed
        }
        if (!plan.ok) {
            s.error = plan.error;
            return s;
        }
        StepSpec st;
        st.kind = StepSpec::Packages;
        st.targets = pacmanTargets;
        st.expected = plan.names();
        st.title = tr("Install %1").arg(pacmanTargets.join(QStringLiteral(", ")));
        st.detail = pacmanWhy.join(QLatin1Char(' '));
        st.commands = {QStringLiteral("pacman -Syu --needed -- %1").arg(pacmanTargets.join(QLatin1Char(' ')))};
        s.steps << st;
        s.packages = plan.names();
        s.downloadBytes = plan.downloadBytes;
        s.upgradeCount = int(plan.upgrade.size());
        s.systemUpgrade = plan.systemUpgrade;
        if (plan.systemUpgrade) {
            s.notes << tr("Your system is behind the package lists, so Arch requires updating it together with this "
                          "install (%n package(s) are upgraded).",
                          nullptr, s.upgradeCount);
        }
        s.notes << plan.warnings;
    }

    if (id == QLatin1String("flatpak")) {
        StepSpec st;
        st.kind = StepSpec::FlathubRemote;
        st.title = tr("Add Flathub");
        st.detail = tr("Adds the Flathub store, where most Flatpak apps live, to Flatpak. Flatpak asks you to "
                       "authenticate for this.");
        st.commands = {Executors::flathubRemoteCommand()};
        s.steps << st;
    } else if (id == QLatin1String("snap")) {
        StepSpec st;
        st.kind = StepSpec::SnapdService;
        st.title = tr("Switch snapd on");
        st.detail = tr("Starts the snapd service now and at every boot, and links /snap so classic snaps work.");
        st.commands = Executors::snapdSetupCommands();
        s.steps << st;
        s.notes << tr("A restart or logging out and in again may be needed before snap apps appear in the "
                      "application menu.");
    }
    return s;
}

QVariantList SourceSetup::sources() const
{
    QVariantList out;
    for (const QString &id : allIds()) {
        const Setup s = build(id, false);
        QString text, summary, icon;
        if (id == QLatin1String("flatpak")) {
            summary = tr("Sandboxed apps from Flathub.");
            icon = QStringLiteral("flatpak-discover");
        } else if (id == QLatin1String("snap")) {
            summary = tr("Apps from the Snap store, run by the snapd service.");
            icon = QStringLiteral("package-x-generic");
        } else if (id == QLatin1String("aur")) {
            summary = tr("Community recipes, built on this machine from source after you read them.");
            icon = QStringLiteral("package-x-generic");
        } else {
            summary = tr("Single-file apps you download, run and keep yourself.");
            icon = QStringLiteral("application-x-executable");
        }
        QString action;
        if (s.state == QLatin1String("ready")) {
            text = tr("Ready to use");
        } else if (!s.error.isEmpty()) {
            text = tr("Cannot be set up here: %1").arg(s.error);
        } else if (s.state == QLatin1String("needsAur")) {
            text = tr("snapd is not in your repositories; it comes from the AUR. Build it from there, and Wrangler "
                      "will switch it on afterwards.");
            action = QStringLiteral("aurSnapd");
        } else if (s.state == QLatin1String("needsAurSetup")) {
            text = tr("snapd comes from the AUR, so set up the AUR first.");
            action = QStringLiteral("setupAur");
        } else if (s.state == QLatin1String("manual")) {
            text = s.notes.join(QLatin1Char(' '));
        } else {
            text = tr("Not set up yet");
        }
        out.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), s.name},
            {QStringLiteral("icon"), icon},
            {QStringLiteral("summary"), summary},
            {QStringLiteral("state"), s.state},
            {QStringLiteral("stateText"), text},
            {QStringLiteral("canEnable"),
             s.state == QLatin1String("available") && s.error.isEmpty() && !s.steps.isEmpty()},
            {QStringLiteral("action"), action},
        });
    }
    return out;
}

QVariantMap SourceSetup::preview(const QString &id) const
{
    const Setup s = build(id, true);
    QVariantList steps;
    QStringList commands;
    for (const StepSpec &st : s.steps) {
        steps.append(QVariantMap{{QStringLiteral("title"), st.title},
                                 {QStringLiteral("detail"), st.detail},
                                 {QStringLiteral("commands"), st.commands}});
        commands << st.commands;
    }
    const bool nothing = s.steps.isEmpty();
    return {{QStringLiteral("id"), id},
            {QStringLiteral("title"), tr("Set up %1").arg(s.name)},
            {QStringLiteral("ok"), s.error.isEmpty() && !nothing && s.state == QLatin1String("available")},
            {QStringLiteral("error"), s.error},
            {QStringLiteral("state"), s.state},
            {QStringLiteral("steps"), steps},
            {QStringLiteral("commands"), commands},
            {QStringLiteral("packages"), s.packages},
            {QStringLiteral("downloadBytes"), s.downloadBytes},
            {QStringLiteral("upgradeCount"), s.upgradeCount},
            {QStringLiteral("systemUpgrade"), s.systemUpgrade},
            {QStringLiteral("notes"), s.notes},
            {QStringLiteral("needsHelper"), m_exec.mode() == Executors::Real && !KAuthJob::helperInstalled()}};
}

int SourceSetup::enable(const QString &id)
{
    const Setup s = build(id, true);
    if (!s.error.isEmpty() || s.steps.isEmpty() || s.state != QLatin1String("available")) {
        Q_EMIT notice(s.error.isEmpty() ? tr("There is nothing to set up for %1.").arg(s.name) : s.error);
        return 0;
    }
    if (m_exec.mode() == Executors::Real && !KAuthJob::helperInstalled()) {
        Q_EMIT notice(tr("The Wrangler helper is not installed, so system changes cannot be made from here."));
        return 0;
    }
    const Executors ex = m_exec;
    QList<SequenceJob::Step> steps;
    QStringList commands;
    for (const StepSpec &st : s.steps) {
        commands << st.commands;
        switch (st.kind) {
        case StepSpec::Packages:
            steps.append({st.title, [ex, targets = st.targets, expected = st.expected] {
                              return ex.installPackages(targets, expected);
                          }});
            break;
        case StepSpec::FlathubRemote:
            steps.append({st.title, [ex] { return ex.addFlathubRemote(); }});
            break;
        case StepSpec::SnapdService:
            steps.append({st.title, [ex] { return ex.setupSnapd(); }});
            break;
        }
    }
    const int job = m_queue->enqueue(
        tr("Set up %1").arg(s.name), Source::Native, [steps] { return new SequenceJob(steps); }, commands);
    m_pending.insert(job, id);
    return job;
}
} // namespace Wrangler

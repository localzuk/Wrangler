// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceSetup.h"

#include <algorithm>

#include "appimage/HubInstallJob.h"
#include "aur/AurInstall.h"
#include "backends/flatpak/FlatpakOps.h"
#include "jobs/KAuthJob.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
const QStringList &allIds()
{
    static const QStringList ids{QStringLiteral("flatpak"),  QStringLiteral("snap"),     QStringLiteral("aur"),
                                 QStringLiteral("appimage"), QStringLiteral("multilib"), QStringLiteral("steam"),
                                 QStringLiteral("lutris"),   QStringLiteral("heroic"),   QStringLiteral("prism"),
                                 QStringLiteral("bottles"),  QStringLiteral("itch"),     QStringLiteral("curseforge")};
    return ids;
}

// The launchers beyond Steam, Lutris and Heroic, and the ways each can be had.
struct Launcher {
    const char *id;
    const char *name;
    const char *program;
    const char *flatpak; // Flathub id, or ""
    const char *package; // a package the repositories may offer, or ""
};
const Launcher kExtraLaunchers[] = {
    {"prism", "Prism Launcher", "prismlauncher", "org.prismlauncher.PrismLauncher", "prismlauncher"},
    {"bottles", "Bottles", "bottles", "com.usebottles.bottles", "bottles"},
    {"itch", "itch.io app", "itch", "io.itch.itch", ""},
    {"curseforge", "CurseForge", "curseforge", "", ""}};

const Launcher *extraLauncher(const QString &id)
{
    for (const Launcher &l : kExtraLaunchers) {
        if (id == QLatin1String(l.id)) {
            return &l;
        }
    }
    return nullptr;
}

QString flatpakArch()
{
    const QString cpu = QSysInfo::currentCpuArchitecture();
    return cpu == QLatin1String("arm64") ? QStringLiteral("aarch64") : cpu;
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
    p.hasFile = [](const QString &dir, const QStringList &patterns) {
        return !QDir(dir).entryList(patterns, QDir::Files | QDir::NoDotAndDotDot).isEmpty();
    };
    p.aurHelper = [] { return detectAurHelper(); };
    p.multilibEnabled = [] {
        QProcess proc;
        proc.start(QStringLiteral("pacman-conf"), {QStringLiteral("--repo-list")});
        if (!proc.waitForFinished(5000)) {
            proc.kill();
            return true; // cannot tell: do not offer to edit pacman.conf
        }
        return QString::fromUtf8(proc.readAllStandardOutput())
            .split(QLatin1Char('\n'))
            .contains(QStringLiteral("multilib"));
    };
    return p;
}

SourceSetup::Probe SourceSetup::Probe::demo()
{
    Probe p;
    p.hasExecutable = [](const QString &) { return false; };
    p.pathExists = [](const QString &) { return false; };
    p.flathubConfigured = [] { return false; };
    p.packageInstalled = [](const QString &) { return false; };
    p.inRepo = [](const QString &n) { return n != QLatin1String("snapd") && n != QLatin1String("steam"); };
    p.plan = [](const QStringList &targets) {
        Alpm::Plan plan;
        plan.ok = true;
        for (const QString &t : targets) {
            Alpm::PackageChange c;
            c.name = t;
            plan.install.append(c);
        }
        return plan;
    };
    p.hasFile = [](const QString &, const QStringList &) { return false; };
    p.aurHelper = [] { return QString(); };
    p.multilibEnabled = [] { return false; };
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
                if (source != QLatin1String("flatpak") && source != QLatin1String("snap") &&
                    source != QLatin1String("appimage")) {
                    Q_EMIT sourcesChanged();
                    Q_EMIT setupFinished(source, ok);
                    return; // a game launcher or a repository: nothing to switch on in Wrangler
                }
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
    if (id == QLatin1String("multilib")) {
        return tr("The multilib repository");
    }
    if (id == QLatin1String("steam")) {
        return tr("Steam");
    }
    if (id == QLatin1String("lutris")) {
        return tr("Lutris");
    }
    if (id == QLatin1String("heroic")) {
        return tr("Heroic Games Launcher");
    }
    if (const Launcher *l = extraLauncher(id)) {
        return tr(l->name);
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
    } else if (id == QLatin1String("multilib")) {
        if (m_probe.multilibEnabled()) {
            s.state = QStringLiteral("ready");
            return s;
        }
        StepSpec on;
        on.kind = StepSpec::EnableMultilib;
        on.title = tr("Switch on the multilib repository");
        on.detail =
            tr("Uncomments the [multilib] section of /etc/pacman.conf, which holds the 32-bit libraries Steam and "
               "many games need. A copy of the file is kept as /etc/pacman.conf.wrangler-bak.");
        on.commands = Executors::multilibCommands();
        StepSpec sync;
        sync.kind = StepSpec::RefreshDatabases;
        sync.title = tr("Download the new package list");
        sync.detail =
            tr("Fetches the package lists again so the multilib packages can be found. Nothing is installed.");
        sync.commands = {QStringLiteral("pacman -Sy")};
        s.steps << on << sync;
        s.notes << tr("Refreshing the package lists on its own is safe only because Wrangler always updates the whole "
                      "system with any install. Install Steam (or update) soon after.");
        return s;
    } else if (id == QLatin1String("steam") || id == QLatin1String("lutris") || id == QLatin1String("heroic")) {
        const QString program = id == QLatin1String("heroic") ? QStringLiteral("heroic") : id;
        if (m_probe.hasExecutable(program)) {
            s.state = QStringLiteral("ready");
            return s;
        }
        QString package = id;
        if (id == QLatin1String("heroic")) {
            package = m_probe.inRepo(QStringLiteral("heroic-games-launcher-bin"))
                          ? QStringLiteral("heroic-games-launcher-bin")
                      : m_probe.inRepo(QStringLiteral("heroic-games-launcher"))
                          ? QStringLiteral("heroic-games-launcher")
                          : QString();
        }
        if (package.isEmpty() || !m_probe.inRepo(package)) {
            if (id == QLatin1String("steam") && !m_probe.multilibEnabled()) {
                s.state = QStringLiteral("needsMultilib");
            } else if (id == QLatin1String("heroic")) {
                s.state = m_probe.aurHelper().isEmpty() ? QStringLiteral("needsAurSetup") : QStringLiteral("needsAur");
            } else {
                s.state = QStringLiteral("manual");
                s.notes << tr("%1 is not in your configured repositories. Check that the right repositories are on, or "
                              "install the Flatpak version from the Browse page.")
                               .arg(nameOf(id));
            }
            return s;
        }
        addPackages({package}, tr("Install %1").arg(nameOf(id)),
                    tr("Installs the %1 package from your configured repositories.").arg(package));
    } else if (const Launcher *l = extraLauncher(id)) {
        const QString home = m_home.isEmpty() ? QDir::homePath() : m_home;
        const QString flatpakId = QString::fromLatin1(l->flatpak);
        const bool isAppImage = id == QLatin1String("curseforge");
        const bool haveApp =
            m_probe.hasExecutable(QString::fromLatin1(l->program)) ||
            (!flatpakId.isEmpty() && (m_probe.pathExists(home + QStringLiteral("/.var/app/") + flatpakId) ||
                                      m_probe.pathExists(QStringLiteral("/var/lib/flatpak/app/") + flatpakId))) ||
            (isAppImage && m_probe.hasFile && [&] {
                for (const QString &dir :
                     QStringList{m_appImagePaths.library, home + QStringLiteral("/Applications")}) {
                    if (m_probe.hasFile(dir, {QStringLiteral("*urse*orge*.AppImage")})) {
                        return true;
                    }
                }
                return false;
            }());
        if (haveApp) {
            s.state = QStringLiteral("ready");
            return s;
        }
        const QString package = QString::fromLatin1(l->package);
        if (isAppImage) {
            // The publisher's own AppImage. It needs the old FUSE 2 library to start.
            if (!fuse2Present(m_probe.pathExists)) {
                addPackages({QStringLiteral("fuse2")}, tr("Install FUSE 2"),
                            tr("AppImages need the old FUSE 2 library to start. Installs the fuse2 package."));
            }
            StepSpec dl;
            dl.kind = StepSpec::DownloadAppImage;
            dl.title = tr("Download CurseForge");
            dl.detail = tr("Downloads CurseForge's AppImage from curseforge.overwolf.com, CurseForge's own download "
                           "address, into your AppImage library, and adds it to the application menu. CurseForge "
                           "publishes no checksum, so Wrangler checks it is a real AppImage and records its SHA-256. "
                           "CurseForge keeps itself up to date from then on, and Wrangler tells you when a newer "
                           "version is waiting.");
            dl.url = m_curseForgeUrl;
            dl.fileName = QStringLiteral("CurseForge.AppImage");
            dl.commands = {QStringLiteral("curl -L -o %1/CurseForge.AppImage %2").arg(m_appImagePaths.library, dl.url),
                           QStringLiteral("chmod +x %1/CurseForge.AppImage").arg(m_appImagePaths.library)};
            s.steps << dl;
            s.notes << tr("CurseForge officially supports Ubuntu. It runs as an AppImage on other distributions, "
                          "including this one, but is not tested there.");
        } else if (!package.isEmpty() && m_probe.inRepo(package)) {
            addPackages({package}, tr("Install %1").arg(nameOf(id)),
                        tr("Installs the %1 package from your configured repositories.").arg(package));
        } else if (!m_probe.hasExecutable(QStringLiteral("flatpak")) || !m_probe.flathubConfigured()) {
            s.state = QStringLiteral("needsFlatpak");
            return s;
        } else {
            StepSpec fp;
            fp.kind = StepSpec::FlatpakApp;
            fp.title = tr("Install %1 from Flathub").arg(nameOf(id));
            fp.detail =
                tr("Installs the %1 Flatpak from Flathub. Flatpak asks you to authenticate for this.").arg(flatpakId);
            fp.flatpakId = flatpakId;
            fp.commands = {QStringLiteral("flatpak install -y flathub %1").arg(flatpakId)};
            s.steps << fp;
        }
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
    // Downloading comes after the packages it needs (an AppImage wants FUSE 2 to start).
    std::stable_partition(s.steps.begin(), s.steps.end(),
                          [](const StepSpec &st) { return st.kind != StepSpec::DownloadAppImage; });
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
        } else if (id == QLatin1String("multilib")) {
            summary =
                tr("32-bit libraries that Steam and many games need. Part of Arch, just switched off by default.");
            icon = QStringLiteral("preferences-system");
        } else if (id == QLatin1String("steam")) {
            summary = tr("Valve's game store and launcher, installed natively.");
            icon = QStringLiteral("steam");
        } else if (id == QLatin1String("lutris")) {
            summary = tr("Runs games from many stores and platforms, with Wine and emulators.");
            icon = QStringLiteral("lutris");
        } else if (id == QLatin1String("heroic")) {
            summary = tr("An open launcher for Epic, GOG and Amazon games.");
            icon = QStringLiteral("heroic");
        } else if (id == QLatin1String("prism")) {
            summary = tr("Minecraft instances with their own mods and Java, side by side.");
            icon = QStringLiteral("prismlauncher");
        } else if (id == QLatin1String("bottles")) {
            summary = tr("Windows apps and games in separate Wine prefixes, each with its own settings.");
            icon = QStringLiteral("com.usebottles.bottles");
        } else if (id == QLatin1String("itch")) {
            summary = tr("The itch.io app: indie games and tools you bought or downloaded there.");
            icon = QStringLiteral("itch");
        } else if (id == QLatin1String("curseforge")) {
            summary = tr("Minecraft modpacks and mods from CurseForge, as the publisher's own AppImage.");
            icon = QStringLiteral("curseforge");
        } else {
            summary = tr("Single-file apps you download, run and keep yourself.");
            icon = QStringLiteral("application-x-executable");
        }
        QString action;
        const bool launcher = id == QLatin1String("steam") || id == QLatin1String("lutris") ||
                              id == QLatin1String("heroic") || extraLauncher(id) != nullptr;
        if (id == QLatin1String("multilib") && s.state == QLatin1String("ready")) {
            continue; // only worth a card while Steam is waiting for it
        }
        if (s.state == QLatin1String("ready")) {
            text = tr("Ready to use");
        } else if (!s.error.isEmpty()) {
            text = tr("Cannot be set up here: %1").arg(s.error);
        } else if (s.state == QLatin1String("needsAur")) {
            const QString pkg =
                id == QLatin1String("heroic") ? QStringLiteral("heroic-games-launcher-bin") : QStringLiteral("snapd");
            text =
                id == QLatin1String("heroic")
                    ? tr("Heroic is not in your repositories; it comes from the AUR. Find and build it there.")
                    : tr("snapd is not in your repositories; it comes from the AUR. Build it from there, and Wrangler "
                         "will switch it on afterwards.");
            action = QStringLiteral("aur:") + pkg;
        } else if (s.state == QLatin1String("needsAurSetup")) {
            text = id == QLatin1String("heroic") ? tr("Heroic comes from the AUR, so set up the AUR first.")
                                                 : tr("snapd comes from the AUR, so set up the AUR first.");
            action = QStringLiteral("setupAur");
        } else if (s.state == QLatin1String("needsFlatpak")) {
            text = tr("%1 comes from Flathub as a Flatpak. Set up Flatpak and Flathub first.").arg(s.name);
            action = QStringLiteral("setup:flatpak");
        } else if (s.state == QLatin1String("needsMultilib")) {
            text =
                tr("Steam lives in the multilib repository, which is switched off on this system. Switch it on first.");
            action = QStringLiteral("setup:multilib");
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
            {QStringLiteral("group"),
             launcher || id == QLatin1String("multilib") ? QStringLiteral("launchers") : QStringLiteral("sources")},
        });
    }
    return out;
}

void SourceSetup::loadSources()
{
    const int gen = ++m_sourcesGeneration; // "Check again" while a check runs: only the newest answer counts
    auto *w = new QFutureWatcher<QVariantList>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, gen] {
        w->deleteLater();
        if (gen == m_sourcesGeneration) {
            Q_EMIT sourcesLoaded(w->result());
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([this] { return sources(); })));
}

void SourceSetup::loadPreview(const QString &id)
{
    auto *w = new QFutureWatcher<QVariantMap>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, id] {
        w->deleteLater();
        Q_EMIT previewLoaded(id, w->result());
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, id] { return preview(id); })));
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
        case StepSpec::EnableMultilib:
            steps.append({st.title, [ex] { return ex.enableMultilib(); }});
            break;
        case StepSpec::RefreshDatabases:
            steps.append({st.title, [ex] { return ex.refreshDatabases(); }});
            break;
        case StepSpec::FlatpakApp:
            steps.append({st.title, [ex, id = st.flatpakId] {
                              const QString ref = QStringLiteral("app/%1/%2/stable").arg(id, flatpakArch());
                              return ex.installFlatpak(FlatpakOps::installationForRemote(QStringLiteral("flathub")),
                                                       QStringLiteral("flathub"), ref);
                          }});
            break;
        case StepSpec::DownloadAppImage:
            steps.append(
                {st.title,
                 [ex, paths = m_appImagePaths, url = st.url, name = st.fileName, cmds = st.commands]() -> Job * {
                     if (ex.mode() == Executors::DryRun) {
                         return new DryRunJob(cmds);
                     }
                     return HubInstallJob::official(paths, url, name, tr("CurseForge"), true);
                 }});
            break;
        }
    }
    const int job = m_queue->enqueue(
        tr("Set up %1").arg(s.name), Source::Native, [steps] { return new SequenceJob(steps); }, commands);
    m_pending.insert(job, id);
    return job;
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/AlpmOps.h"
#include "helper/FlatpakSystem.h"

#include <KAuth/ActionReply>
#include <KAuth/HelperSupport>

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVariantMap>

using namespace KAuth;

// Runs as root, started by the KAuth D-Bus service after polkit has approved the action. Every operation
// uses the real system paths: the caller cannot choose a different root or database.
class AlpmHelper : public QObject
{
    Q_OBJECT
  public Q_SLOTS:
    ActionReply remove(const QVariantMap &args)
    {
        const Wrangler::Alpm::Result r =
            Wrangler::Alpm::removePackages(context(), args.value(QStringLiteral("packages")).toStringList(),
                                           args.value(QStringLiteral("nosave")).toBool());
        return reply(r);
    }

    ActionReply markreason(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::setReason(context(), args.value(QStringLiteral("packages")).toStringList(),
                                               args.value(QStringLiteral("explicit")).toBool()));
    }

    // One authorisation for the whole "update everything": refresh the pacman lists, upgrade exactly the packages the
    // user was shown, then update the system-wide Flatpak items they were shown. Either part may be empty. Stops at the
    // first part that fails, so a broken pacman update never goes on to change Flatpak. `takeover`: installed packages
    // the user agreed may be removed because a new package takes over from them; re-checked by upgradeSystem.
    ActionReply updatesystem(const QVariantMap &args)
    {
        const QStringList expected = args.value(QStringLiteral("expected")).toStringList();
        const QStringList takeOver = args.value(QStringLiteral("takeover")).toStringList();
        const QStringList flatpaks = args.value(QStringLiteral("flatpak")).toStringList();
        if (expected.isEmpty() && flatpaks.isEmpty()) {
            return reply(Wrangler::Alpm::Result{false, false, QStringLiteral("There is nothing to update"), {}});
        }
        auto say = [](const QString &line) { HelperSupport::progressStep(QVariantMap{{QStringLiteral("log"), line}}); };
        const int steps = (expected.isEmpty() ? 0 : 2) + (flatpaks.isEmpty() ? 0 : 1);
        int step = 0;
        Wrangler::Alpm::Result last;
        last.ok = true;
        if (!expected.isEmpty()) {
            say(QStringLiteral("── Step %1 of %2: refresh the package lists ──").arg(++step).arg(steps));
            last = Wrangler::Alpm::refreshDatabases(context());
            if (!last.ok) {
                return reply(last);
            }
            say(QStringLiteral("── Step %1 of %2: install the pacman updates ──").arg(++step).arg(steps));
            last = Wrangler::Alpm::upgradeSystem(context(), expected, takeOver);
            if (!last.ok) {
                return reply(last);
            }
        }
        if (!flatpaks.isEmpty()) {
            say(QStringLiteral("── Step %1 of %2: update the system-wide Flatpak items ──").arg(++step).arg(steps));
            last = Wrangler::Alpm::updateSystemFlatpaks(context(), flatpaks);
        }
        return reply(last);
    }

    // Both read the real pacman.conf through pacman-conf; the caller only says WHAT to install.
    // `setaside`: files the user agreed may be moved out of the way. They are re-checked here, as root: only files
    // pacman itself reports as in the way of this very install, and that no package owns, are ever moved.
    ActionReply install(const QVariantMap &args)
    {
        Wrangler::Alpm::InstallOptions options;
        options.setAside = args.value(QStringLiteral("setaside")).toStringList();
        options.oneByOne = args.value(QStringLiteral("onebyone")).toBool();
        return reply(Wrangler::Alpm::installPackages(context(), args.value(QStringLiteral("packages")).toStringList(),
                                                     args.value(QStringLiteral("expected")).toStringList(), options));
    }

    ActionReply upgrade(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::upgradeSystem(context(), args.value(QStringLiteral("expected")).toStringList(),
                                                   args.value(QStringLiteral("takeover")).toStringList()));
    }

    ActionReply refresh(const QVariantMap &) { return reply(Wrangler::Alpm::refreshDatabases(context())); }

    ActionReply cleancache(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::removeCacheFiles(context(), args.value(QStringLiteral("files")).toStringList()));
    }

    // Deletes software somebody installed by hand. Each path is re-checked here, as root: directly in /opt or in
    // /usr/local, not owned by a package, not reached through a symlink.
    ActionReply removeunmanaged(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::removeUnmanaged(context(), args.value(QStringLiteral("paths")).toStringList()));
    }

    // Turns on the [multilib] repository: uncomments its header and its Include line, nothing else, keeping a copy
    // of the file first. No arguments from the caller.
    ActionReply enablemultilib(const QVariantMap &)
    {
        const QString path = QStringLiteral("/etc/pacman.conf");
        QFile in(path);
        if (!in.open(QIODevice::ReadOnly)) {
            ActionReply r = ActionReply::HelperErrorReply();
            r.setErrorDescription(QStringLiteral("Could not read /etc/pacman.conf"));
            return r;
        }
        bool already = false, changed = false;
        const QString text = Wrangler::Alpm::enableMultilibText(QString::fromUtf8(in.readAll()), &already, &changed);
        in.close();
        if (already) {
            HelperSupport::progressStep(
                QVariantMap{{QStringLiteral("log"), QStringLiteral("[multilib] is already enabled")}});
            return ActionReply::SuccessReply();
        }
        if (!changed) {
            ActionReply r = ActionReply::HelperErrorReply();
            r.setErrorDescription(
                QStringLiteral("No commented-out [multilib] section was found in /etc/pacman.conf. "
                               "Add it by hand (see the Arch wiki: Official repositories, multilib)."));
            return r;
        }
        QFile::remove(path + QStringLiteral(".wrangler-bak"));
        if (!QFile::copy(path, path + QStringLiteral(".wrangler-bak"))) {
            ActionReply r = ActionReply::HelperErrorReply();
            r.setErrorDescription(
                QStringLiteral("Could not make a backup copy of /etc/pacman.conf, so nothing was changed"));
            return r;
        }
        QSaveFile save(path);
        save.setDirectWriteFallback(false);
        if (!save.open(QIODevice::WriteOnly) || save.write(text.toUtf8()) < 0 || !save.commit()) {
            ActionReply r = ActionReply::HelperErrorReply();
            r.setErrorDescription(QStringLiteral("Could not write /etc/pacman.conf"));
            return r;
        }
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
        HelperSupport::progressStep(QVariantMap{
            {QStringLiteral("log"),
             QStringLiteral("[multilib] enabled in /etc/pacman.conf (a copy is at /etc/pacman.conf.wrangler-bak)")}});
        return ActionReply::SuccessReply();
    }

    // Switches snapd on after the snapd package is installed. Fixed commands, no arguments from the caller.
    ActionReply setupsnapd(const QVariantMap &)
    {
        auto run = [](const QString &program, const QStringList &args, QString *output) {
            QProcess p;
            p.setProcessChannelMode(QProcess::MergedChannels);
            p.start(program, args);
            const bool ok = p.waitForStarted(5000) && p.waitForFinished(120000) &&
                            p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
            *output = QString::fromUtf8(p.readAll()).trimmed();
            return ok;
        };
        QString out;
        HelperSupport::progressStep(
            QVariantMap{{QStringLiteral("log"), QStringLiteral("systemctl enable --now snapd.socket")}});
        if (!run(QStringLiteral("systemctl"),
                 {QStringLiteral("enable"), QStringLiteral("--now"), QStringLiteral("snapd.socket")}, &out)) {
            ActionReply r = ActionReply::HelperErrorReply();
            r.setErrorDescription(out.isEmpty() ? QStringLiteral("systemctl could not enable snapd.socket") : out);
            return r;
        }
        if (!out.isEmpty()) {
            HelperSupport::progressStep(QVariantMap{{QStringLiteral("log"), out}});
        }
        // Classic snaps expect /snap; Arch keeps the snap directory under /var/lib/snapd.
        if (!QFileInfo::exists(QStringLiteral("/snap")) && !QFileInfo(QStringLiteral("/snap")).isSymLink()) {
            HelperSupport::progressStep(
                QVariantMap{{QStringLiteral("log"), QStringLiteral("ln -s /var/lib/snapd/snap /snap")}});
            if (!QFile::link(QStringLiteral("/var/lib/snapd/snap"), QStringLiteral("/snap"))) {
                ActionReply r = ActionReply::HelperErrorReply();
                r.setErrorDescription(QStringLiteral("Could not create the /snap link"));
                return r;
            }
        }
        return ActionReply::SuccessReply();
    }

  private:
    static Wrangler::Alpm::Context context()
    {
        Wrangler::Alpm::Context ctx; // defaults are the live system
        ctx.log = [](const QString &line) { HelperSupport::progressStep(QVariantMap{{QStringLiteral("log"), line}}); };
        ctx.progress = [](int percent) { HelperSupport::progressStep(percent); };
        ctx.status = [](const QVariantMap &s) {
            HelperSupport::progressStep(QVariantMap{{QStringLiteral("status"), s}});
        };
        return ctx;
    }

    static ActionReply reply(const Wrangler::Alpm::Result &r)
    {
        ActionReply out = r.ok ? ActionReply::SuccessReply() : ActionReply::HelperErrorReply();
        if (!r.ok) {
            out.setErrorDescription(r.error);
        }
        out.addData(QStringLiteral("busy"), r.busy);
        out.addData(QStringLiteral("affected"), r.affected);
        out.addData(QStringLiteral("installed"), r.installedTargets);
        out.addData(QStringLiteral("setAside"), r.setAside);
        return out;
    }
};

KAUTH_HELPER_MAIN("net.tonyayre.wrangler.alpm", AlpmHelper)

#include "main.moc"

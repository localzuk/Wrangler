// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/AlpmOps.h"

#include <KAuth/ActionReply>
#include <KAuth/HelperSupport>

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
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

    // Both read the real pacman.conf through pacman-conf; the caller only says WHAT to install.
    ActionReply install(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::installPackages(context(), args.value(QStringLiteral("packages")).toStringList(),
                                                     args.value(QStringLiteral("expected")).toStringList()));
    }

    ActionReply upgrade(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::upgradeSystem(context(), args.value(QStringLiteral("expected")).toStringList()));
    }

    ActionReply refresh(const QVariantMap &) { return reply(Wrangler::Alpm::refreshDatabases(context())); }

    ActionReply cleancache(const QVariantMap &args)
    {
        return reply(Wrangler::Alpm::removeCacheFiles(context(), args.value(QStringLiteral("files")).toStringList()));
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
        return out;
    }
};

KAUTH_HELPER_MAIN("net.tonyayre.wrangler.alpm", AlpmHelper)

#include "main.moc"

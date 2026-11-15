// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/AlpmOps.h"

#include <KAuth/ActionReply>
#include <KAuth/HelperSupport>

#include <QObject>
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

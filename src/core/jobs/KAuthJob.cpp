// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jobs/KAuthJob.h"

#include "helper/AlpmOps.h"

#include <KAuth/Action>
#include <KAuth/ActionReply>
#include <KAuth/ExecuteJob>

#include <QFile>
#include <QFileInfo>
#include <QTimer>

namespace Wrangler
{
namespace
{
constexpr int MaxWaitSeconds = 180;
// How long one helper call may run before the caller gives up on its reply. KAuth's default is D-Bus's 25 seconds,
// far too short for downloading and installing a few hundred packages; the helper itself would carry on regardless,
// leaving a task that reports failure for work that is still going. Six hours: long enough for any real update.
constexpr int HelperTimeoutMs = 6 * 60 * 60 * 1000;
} // namespace

KAuthJob::KAuthJob(const QString &actionId, const QVariantMap &arguments, QObject *parent)
    : Job(parent), m_action(actionId), m_args(arguments)
{
}

bool KAuthJob::helperInstalled()
{
    // KAuth::Action::isValid() only checks that the names are set, so look for the installed pieces themselves:
    // the polkit policy, and the D-Bus service file that points at an executable helper.
    if (!QFileInfo::exists(QStringLiteral("/usr/share/polkit-1/actions/net.tonyayre.wrangler.alpm.policy"))) {
        return false;
    }
    QFile service(QStringLiteral("/usr/share/dbus-1/system-services/net.tonyayre.wrangler.alpm.service"));
    if (!service.open(QIODevice::ReadOnly)) {
        return false;
    }
    while (!service.atEnd()) {
        const QByteArray line = service.readLine().trimmed();
        if (line.startsWith("Exec=")) {
            const QFileInfo helper(QString::fromUtf8(line.mid(5)).section(QLatin1Char(' '), 0, 0));
            return helper.isFile() && helper.isExecutable();
        }
    }
    return false;
}

void KAuthJob::start()
{
    if (!helperInstalled()) {
        log(tr("The Wrangler helper is not installed on this system, so package changes are unavailable."));
        log(tr("It is installed together with Wrangler (cmake --install, as root). Nothing was changed."));
        finish({false, tr("The Wrangler helper is not installed")});
        return;
    }
    m_wait = new QTimer(this);
    m_wait->setInterval(2000);
    connect(m_wait, &QTimer::timeout, this, &KAuthJob::attempt);
    attempt();
}

void KAuthJob::attempt()
{
    if (cancelRequested()) {
        m_wait->stop();
        finish({false, tr("Cancelled")});
        return;
    }
    const Alpm::Context live; // defaults are the real system
    if (Alpm::lockHeld(live)) {
        // Another package manager is working. Wait for it instead of failing.
        if (m_waited == 0) {
            const QStringList who = Alpm::runningPackageManagers();
            log(tr("Waiting for %1 to finish…")
                    .arg(who.isEmpty() ? tr("another package manager") : who.join(QStringLiteral(", "))));
        }
        m_waited += 2;
        if (m_waited > MaxWaitSeconds) {
            m_wait->stop();
            finish({false, tr("Another package manager was still running after %1 seconds").arg(MaxWaitSeconds)});
            return;
        }
        m_wait->start();
        return;
    }
    m_wait->stop();
    execute();
}

void KAuthJob::execute()
{
    KAuth::Action action(m_action);
    action.setHelperId(QString::fromLatin1(HelperId));
    action.setArguments(m_args);
    action.setTimeout(HelperTimeoutMs);
    m_exec = action.execute();
    connect(m_exec, &KAuth::ExecuteJob::newData, this, [this](const QVariantMap &data) {
        if (data.contains(QStringLiteral("log"))) {
            log(data.value(QStringLiteral("log")).toString());
        }
        if (data.contains(QStringLiteral("status"))) {
            reportStatus(data.value(QStringLiteral("status")).toMap());
        }
    });
    connect(m_exec, &KJob::percentChanged, this,
            [this](KJob *, unsigned long percent) { reportProgress(int(percent)); });
    connect(m_exec, &KJob::result, this, [this](KJob *) {
        const QVariantMap data = m_exec->data();
        if (m_exec->error() == 0) {
            finish({true, tr("Done"), data});
            return;
        }
        QString why = m_exec->errorString();
        if (m_exec->error() == KAuth::ActionReply::AuthorizationDeniedError ||
            m_exec->error() == KAuth::ActionReply::UserCancelledError) {
            why = tr("Permission was not granted, so nothing was changed");
        } else if (why.isEmpty()) {
            why = tr("The helper reported an error");
        }
        log(why);
        finish({false, why, data});
    });
    m_exec->start();
}

void KAuthJob::cancel()
{
    if (m_exec) {
        // The request has gone to the helper, which runs one libalpm transaction as root and has no safe point to
        // stop at. Killing the KAuth job would only stop us listening (and, quietly, never report a result), so
        // the job keeps waiting for the real outcome.
        log(tr("This change is already running with administrator rights and cannot be stopped safely. "
               "It will finish on its own."));
        return;
    }
    Job::cancel(); // still waiting for another package manager: stop at the next check
}
} // namespace Wrangler

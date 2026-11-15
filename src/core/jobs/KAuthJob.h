// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"

#include <QVariantMap>

namespace KAuth
{
class ExecuteJob;
}
class QTimer;

namespace Wrangler
{
// Runs one action of the Wrangler pacman helper as root, after polkit authorisation. Waits politely while
// another package manager holds the database lock.
class KAuthJob : public Job
{
    Q_OBJECT
  public:
    KAuthJob(const QString &actionId, const QVariantMap &arguments, QObject *parent = nullptr);

    void start() override;
    void cancel() override;

    // The helper, its D-Bus service and its polkit policy are installed system-wide.
    static bool helperInstalled();
    static constexpr auto HelperId = "net.tonyayre.wrangler.alpm";

  private:
    void attempt();
    void execute();

    QString m_action;
    QVariantMap m_args;
    KAuth::ExecuteJob *m_exec = nullptr;
    QTimer *m_wait = nullptr;
    int m_waited = 0;
    bool m_cancelled = false;
};
} // namespace Wrangler

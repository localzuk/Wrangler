// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jobs/Job.h"

#include <QMetaObject>
#include <QStringList>
#include <QtConcurrent>

namespace Wrangler
{
void Job::log(const QString &line)
{
    QMetaObject::invokeMethod(this, [this, line] { Q_EMIT logLine(line); }, Qt::QueuedConnection);
}

void Job::reportProgress(int percent)
{
    QMetaObject::invokeMethod(this, [this, percent] { Q_EMIT progress(percent); }, Qt::QueuedConnection);
}

void Job::finish(const JobOutcome &outcome)
{
    QMetaObject::invokeMethod(
        this,
        [this, outcome] {
            if (m_finished) {
                return;
            }
            m_finished = true;
            m_success = outcome.ok;
            m_summary = outcome.summary;
            Q_EMIT finished(outcome.ok);
        },
        Qt::QueuedConnection);
}

FunctionJob::FunctionJob(std::function<JobOutcome(Job &)> work, QObject *parent) : Job(parent), m_work(std::move(work))
{
}

void FunctionJob::start()
{
    (void)QtConcurrent::run([this] {
        const JobOutcome o = m_work(*this);
        finish(o);
    });
}

DryRunJob::DryRunJob(const QStringList &commands, QObject *parent) : Job(parent), m_commands(commands) {}

void DryRunJob::start()
{
    log(tr("Dry run: nothing will be changed. The equivalent commands would be:"));
    for (const QString &c : std::as_const(m_commands)) {
        log(QStringLiteral("  ") + c);
    }
    reportProgress(100);
    finish({true, tr("Dry run: nothing was changed")});
}
} // namespace Wrangler

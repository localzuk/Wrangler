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

void Job::reportStatus(const QVariantMap &status)
{
    QMetaObject::invokeMethod(this, [this, status] { Q_EMIT this->status(status); }, Qt::QueuedConnection);
}

double RateTracker::update(qint64 doneBytes)
{
    if (!m_clock.isValid()) {
        m_clock.start();
        m_lastMs = 0;
        m_lastBytes = doneBytes;
        return m_rate;
    }
    const qint64 now = m_clock.elapsed();
    if (now - m_lastMs < 500) { // too soon to say anything new
        return m_rate;
    }
    const double instant = double(doneBytes - m_lastBytes) * 1000.0 / double(now - m_lastMs);
    // Smoothed, so a stalled second or a burst does not make the estimate jump about.
    m_rate = m_rate <= 0 ? qMax(0.0, instant) : m_rate * 0.7 + qMax(0.0, instant) * 0.3;
    m_lastMs = now;
    m_lastBytes = doneBytes;
    return m_rate;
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
            m_data = outcome.data;
            Q_EMIT finished(outcome.ok);
        },
        Qt::QueuedConnection);
}

void Job::cancel()
{
    const std::lock_guard<std::mutex> lock(m_cancelMutex);
    m_cancelRequested = true;
    if (m_cancelHandler) {
        m_cancelHandler();
    }
}

void Job::setCancelHandler(std::function<void()> handler)
{
    const std::lock_guard<std::mutex> lock(m_cancelMutex);
    m_cancelHandler = std::move(handler);
    if (m_cancelHandler && m_cancelRequested) {
        m_cancelHandler();
    }
}

FunctionJob::FunctionJob(std::function<JobOutcome(Job &)> work, QObject *parent) : Job(parent), m_work(std::move(work))
{
}

FunctionJob::~FunctionJob()
{
    if (m_future.isValid() && !m_future.isFinished()) {
        Job::cancel();
        m_future.waitForFinished();
    }
}

void FunctionJob::start()
{
    m_future = QtConcurrent::run([this] {
        const JobOutcome o = m_work(*this);
        finish(o);
    });
}

SequenceJob::SequenceJob(const QList<Step> &steps, QObject *parent) : Job(parent), m_steps(steps) {}

void SequenceJob::start()
{
    next();
}

void SequenceJob::cancel()
{
    Job::cancel();
    if (m_current) {
        m_current->cancel();
    }
}

void SequenceJob::next()
{
    ++m_index;
    if (m_index >= m_steps.size()) {
        if (m_failed > 0) {
            finish({false, tr("%1 of %n step(s) did not finish", nullptr, int(m_steps.size())).arg(m_failed)});
        } else {
            finish({true, tr("All %n step(s) finished", nullptr, int(m_steps.size()))});
        }
        return;
    }
    if (cancelRequested()) {
        finish({false, tr("Cancelled before step %1 of %2").arg(m_index + 1).arg(m_steps.size())});
        return;
    }
    const Step &s = m_steps.at(m_index);
    log(tr("── Step %1 of %2: %3 ──").arg(m_index + 1).arg(m_steps.size()).arg(s.title));
    m_current = s.make();
    m_current->setParent(this);
    const int index = m_index;
    connect(m_current, &Job::logLine, this, [this](const QString &line) { log(line); });
    connect(m_current, &Job::status, this, [this](const QVariantMap &s) { reportStatus(s); });
    connect(m_current, &Job::progress, this,
            [this, index](int p) { reportProgress((index * 100 + p) / int(m_steps.size())); });
    connect(m_current, &Job::finished, this, [this, index](bool ok) {
        const QString summary = m_current->summary();
        m_current->deleteLater();
        m_current = nullptr;
        if (!ok) {
            log(tr("Step %1 did not finish: %2").arg(index + 1).arg(summary));
            if (!m_steps.at(index).required && !cancelRequested()) {
                ++m_failed;
                next();
                return;
            }
            finish({false, tr("Step %1 of %2 failed: %3").arg(index + 1).arg(m_steps.size()).arg(summary)});
            return;
        }
        if (!summary.isEmpty()) {
            log(summary);
        }
        next();
    });
    m_current->start();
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

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

#include <functional>

namespace Wrangler
{
struct JobOutcome {
    bool ok = false;
    QString summary;
};

// One unit of work with progress, a log, cancellation and a result. The JobQueue owns it and calls start().
// log() and finish() are safe to call from any thread.
class Job : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;

    virtual void start() { finish({false, tr("Nothing to do")}); }
    virtual void cancel() {}

    QString summary() const { return m_summary; }
    bool success() const { return m_success; }
    bool isFinished() const { return m_finished; }

    void log(const QString &line);
    void reportProgress(int percent);
    void finish(const JobOutcome &outcome);

  Q_SIGNALS:
    void progress(int percent);
    void logLine(const QString &line);
    void finished(bool success);

  private:
    QString m_summary;
    bool m_success = false;
    bool m_finished = false;
};

// Runs a function on a worker thread; the function reports through the Job it is given.
class FunctionJob : public Job
{
    Q_OBJECT
  public:
    explicit FunctionJob(std::function<JobOutcome(Job &)> work, QObject *parent = nullptr);
    void start() override;

  private:
    std::function<JobOutcome(Job &)> m_work;
};

// Finishes immediately after logging what it would have done: the dry-run mode for every executor.
class DryRunJob : public Job
{
    Q_OBJECT
  public:
    explicit DryRunJob(const QStringList &commands, QObject *parent = nullptr);
    void start() override;

  private:
    QStringList m_commands;
};
} // namespace Wrangler

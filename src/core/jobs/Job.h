// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QFuture>
#include <QObject>
#include <QString>

#include <atomic>
#include <functional>
#include <mutex>

namespace Wrangler
{
struct JobOutcome {
    bool ok = false;
    QString summary;
};

// One unit of work with progress, a log, cancellation and a result. The JobQueue owns it and calls start().
// log(), finish(), cancelRequested() and setCancelHandler() are safe to call from any thread.
class Job : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;

    virtual void start() { finish({false, tr("Nothing to do")}); }
    // Asks the job to stop. The base version records the request and runs the cancel handler, if one is set; a job
    // that honours it finishes with ok == false, and the queue then shows it as cancelled.
    virtual void cancel();

    bool cancelRequested() const { return m_cancelRequested.load(); }
    // Work running on another thread registers how to interrupt itself (a GCancellable, say) for as long as it can
    // be interrupted, and clears it with {} before the thing it refers to goes away. Runs at once if cancellation
    // was already requested.
    void setCancelHandler(std::function<void()> handler);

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
    std::atomic_bool m_cancelRequested{false};
    std::mutex m_cancelMutex;
    std::function<void()> m_cancelHandler;
};

// Runs a function on a worker thread; the function reports through the Job it is given.
class FunctionJob : public Job
{
    Q_OBJECT
  public:
    explicit FunctionJob(std::function<JobOutcome(Job &)> work, QObject *parent = nullptr);
    // The work holds a reference to this job, so the job waits for it (after asking it to stop).
    ~FunctionJob() override;
    void start() override;

  private:
    std::function<JobOutcome(Job &)> m_work;
    QFuture<void> m_future;
};

// Runs several jobs one after another as a single task: each step's output goes to this job's log under a heading,
// progress is shown per step, and the first failure stops the rest. Steps are made when their turn comes.
class SequenceJob : public Job
{
    Q_OBJECT
  public:
    struct Step {
        QString title;
        std::function<Job *()> make;
    };
    explicit SequenceJob(const QList<Step> &steps, QObject *parent = nullptr);
    void start() override;
    void cancel() override;

  private:
    void next();

    QList<Step> m_steps;
    int m_index = -1;
    Job *m_current = nullptr;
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

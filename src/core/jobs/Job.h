// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QElapsedTimer>
#include <QFuture>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <mutex>

namespace Wrangler
{
struct JobOutcome {
    bool ok = false;
    QString summary;
    QVariantMap data = {}; // anything a bigger task needs to know about how it ended (see the job that sets it)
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
    QVariantMap resultData() const { return m_data; }
    bool success() const { return m_success; }
    bool isFinished() const { return m_finished; }

    void log(const QString &line);
    void reportProgress(int percent);
    // What the job is doing right now, for the progress page. Keys (all optional): "phase" (a short word such as
    // download, verify, install), "text" (a sentence), "done" and "total" (bytes, or -1), "rate" (bytes a second),
    // "step" and "steps" (item n of m), "percent" (0 to 100 for the current phase, or -1 when it cannot be known).
    void reportStatus(const QVariantMap &status);
    void finish(const JobOutcome &outcome);

  Q_SIGNALS:
    void progress(int percent);
    void status(const QVariantMap &status);
    void logLine(const QString &line);
    void finished(bool success);

  private:
    QString m_summary;
    QVariantMap m_data;
    bool m_success = false;
    bool m_finished = false;
    std::atomic_bool m_cancelRequested{false};
    std::mutex m_cancelMutex;
    std::function<void()> m_cancelHandler;
};

// Turns a stream of "this many bytes so far" into a smooth speed and a time left, so a long download can say
// "8.4 MiB/s, about 2 minutes left" rather than only showing a bar. Not thread-safe: use it from one thread.
class RateTracker
{
  public:
    // Feed the total bytes done so far (across all files). Returns bytes a second, smoothed (0 until it is known).
    double update(qint64 doneBytes);
    double rate() const { return m_rate; }
    // Seconds left for `remainingBytes` at the current speed, or -1 when the speed is not known yet.
    static qint64 secondsLeft(qint64 remainingBytes, double rate)
    {
        return rate > 1 && remainingBytes >= 0 ? qint64(remainingBytes / rate) + 1 : -1;
    }

  private:
    QElapsedTimer m_clock;
    qint64 m_lastMs = 0;
    qint64 m_lastBytes = 0;
    double m_rate = 0;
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
// progress is shown per step, and the first failure of a required step stops the rest. A step that is not required
// may fail without stopping the others; the task then ends as failed, saying how many did not finish. Steps are made
// when their turn comes.
class SequenceJob : public Job
{
    Q_OBJECT
  public:
    struct Step {
        QString title;
        std::function<Job *()> make;
        bool required = true;
    };
    explicit SequenceJob(const QList<Step> &steps, QObject *parent = nullptr);
    void start() override;
    void cancel() override;

  private:
    void next();

    QList<Step> m_steps;
    int m_index = -1;
    int m_failed = 0; // steps that were not required and did not finish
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

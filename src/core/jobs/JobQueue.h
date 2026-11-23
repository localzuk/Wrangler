// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"
#include "model/Types.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QSet>

#include <functional>

namespace Wrangler
{
// What to run: a title, which package manager's turn it takes, how to make the job when its turn comes, and the
// equivalent command lines for the log.
struct JobSpec {
    QString title;
    Source source = Source::Native;
    std::function<Job *()> factory;
    QStringList commands;
};

// Runs jobs one at a time per package manager (pacman and the AUR share one) and in parallel across managers.
// Every finished job is appended to a log file, so Activity survives a restart. It is also the model behind the
// Activity page.
class JobQueue : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeCountChanged)
  public:
    enum State { Queued, Running, Succeeded, Failed, Cancelled };
    Q_ENUM(State)
    enum Role {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        SourceNameRole,
        StateRole,
        StateNameRole,
        ProgressRole,
        StartedRole,
        FinishedRole,
        SummaryRole,
        LogRole,
        ActiveRole,
        StatusRole,
        StartedMsRole,
    };

    explicit JobQueue(QObject *parent = nullptr);

    // Where finished jobs are recorded ("" = in memory only). Loads the most recent history.
    void setLogFile(const QString &path);
    // Called when a job ends, e.g. to raise a desktop notification.
    void setNotifier(std::function<void(const QString &title, bool ok, const QString &summary)> notifier)
    {
        m_notifier = std::move(notifier);
    }

    // The factory runs when the job's turn comes. `commands` is the equivalent command line, kept in the log.
    // `after`: a job that has to be over (done, failed or cancelled) before this one starts, even though they are
    // different package managers. Two jobs that each ask for a password must not ask at the same moment.
    int enqueue(const QString &title, Source source, std::function<Job *()> factory, const QStringList &commands = {},
                int after = 0);

    Q_INVOKABLE void cancel(int id);
    Q_INVOKABLE void clearFinished();
    // One job as a map (same keys as the model's roles), for the progress page; empty when the id is unknown.
    Q_INVOKABLE QVariantMap job(int id) const;
    int activeCount() const { return m_active; }
    State stateOf(int id) const;
    QStringList logOf(int id) const;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_records.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  Q_SIGNALS:
    void activeCountChanged();
    void jobChanged(int id);
    // Emitted after the job has been recorded; the app uses it to reload the inventory.
    void jobFinished(int id, bool success, const QString &title, const QString &summary);

  private:
    struct Record {
        int id = 0;
        QString title;
        Source source = Source::Native;
        State state = Queued;
        int progress = 0;
        QDateTime started, finished;
        QString summary;
        QVariantMap status;
        QStringList log;
        QStringList commands;
        std::function<Job *()> factory;
        Job *job = nullptr;
        int after = 0; // wait for this job to end first
    };
    bool waitingFor(const Record &r) const;
    static QString group(Source s)
    {
        return s == Source::Aur ? QStringLiteral("pacman")
                                : (s == Source::Native ? QStringLiteral("pacman") : QString::number(int(s)));
    }
    int rowOf(int id) const;
    void pump();
    void start(int row);
    void finishRecord(int id, bool ok);
    void persist(const Record &r) const;
    static QByteArray recordLine(const Record &r);
    void changed(int row, const QList<int> &roles = {});

    QList<Record> m_records;
    QSet<QString> m_busyGroups;
    QString m_logFile;
    int m_nextId = 1;
    int m_active = 0;
    std::function<void(const QString &, bool, const QString &)> m_notifier;
};
} // namespace Wrangler

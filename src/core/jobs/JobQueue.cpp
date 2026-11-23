// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jobs/JobQueue.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QSaveFile>

namespace Wrangler
{
namespace
{
constexpr int MaxLogLines = 500;
constexpr int MaxHistory = 200;

QString stateName(JobQueue::State s)
{
    switch (s) {
    case JobQueue::Queued:
        return QObject::tr("Waiting");
    case JobQueue::Running:
        return QObject::tr("Running");
    case JobQueue::Succeeded:
        return QObject::tr("Done");
    case JobQueue::Failed:
        return QObject::tr("Failed");
    case JobQueue::Cancelled:
        return QObject::tr("Cancelled");
    }
    return {};
}
} // namespace

JobQueue::JobQueue(QObject *parent) : QAbstractListModel(parent) {}

void JobQueue::setLogFile(const QString &path)
{
    m_logFile = path;
    QFile f(path);
    if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return;
    }
    QList<Record> history;
    while (!f.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
        if (o.isEmpty()) {
            continue;
        }
        Record r;
        r.id = o.value(QLatin1String("id")).toInt();
        r.title = o.value(QLatin1String("title")).toString();
        r.source = static_cast<Source>(o.value(QLatin1String("source")).toInt());
        r.state = static_cast<State>(o.value(QLatin1String("state")).toInt());
        r.started = QDateTime::fromString(o.value(QLatin1String("started")).toString(), Qt::ISODate);
        r.finished = QDateTime::fromString(o.value(QLatin1String("finished")).toString(), Qt::ISODate);
        r.summary = o.value(QLatin1String("summary")).toString();
        r.progress = r.state == Succeeded ? 100 : 0;
        for (const QJsonValue &l : o.value(QLatin1String("log")).toArray()) {
            r.log << l.toString();
        }
        for (const QJsonValue &c : o.value(QLatin1String("commands")).toArray()) {
            r.commands << c.toString();
        }
        history.append(r);
        m_nextId = qMax(m_nextId, r.id + 1);
    }
    if (history.size() > MaxHistory) {
        history = history.mid(history.size() - MaxHistory);
        f.close();
        // The file is only ever appended to; keep it to what is shown, or it grows for as long as Wrangler is used.
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
            for (const Record &r : std::as_const(history)) {
                out.write(recordLine(r));
            }
            out.commit();
        }
    }
    if (history.isEmpty()) {
        return;
    }
    beginInsertRows({}, 0, int(history.size()) - 1);
    m_records = history + m_records;
    endInsertRows();
}

QByteArray JobQueue::recordLine(const Record &r)
{
    QJsonObject o{{QStringLiteral("id"), r.id},
                  {QStringLiteral("title"), r.title},
                  {QStringLiteral("source"), int(r.source)},
                  {QStringLiteral("state"), int(r.state)},
                  {QStringLiteral("started"), r.started.toString(Qt::ISODate)},
                  {QStringLiteral("finished"), r.finished.toString(Qt::ISODate)},
                  {QStringLiteral("summary"), r.summary},
                  {QStringLiteral("log"), QJsonArray::fromStringList(r.log)},
                  {QStringLiteral("commands"), QJsonArray::fromStringList(r.commands)}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

void JobQueue::persist(const Record &r) const
{
    if (m_logFile.isEmpty()) {
        return;
    }
    QDir().mkpath(QFileInfo(m_logFile).absolutePath());
    QFile f(m_logFile);
    if (!f.open(QIODevice::Append)) {
        return;
    }
    f.write(recordLine(r));
}

int JobQueue::rowOf(int id) const
{
    for (int i = 0; i < m_records.size(); ++i) {
        if (m_records.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

JobQueue::State JobQueue::stateOf(int id) const
{
    const int row = rowOf(id);
    return row < 0 ? Failed : m_records.at(row).state;
}

QStringList JobQueue::logOf(int id) const
{
    const int row = rowOf(id);
    return row < 0 ? QStringList() : m_records.at(row).log;
}

int JobQueue::enqueue(const QString &title, Source source, std::function<Job *()> factory, const QStringList &commands,
                      int after)
{
    Record r;
    r.after = after;
    r.id = m_nextId++;
    r.title = title;
    r.source = source;
    r.commands = commands;
    r.factory = std::move(factory);
    beginInsertRows({}, int(m_records.size()), int(m_records.size()));
    m_records.append(std::move(r));
    endInsertRows();
    ++m_active;
    Q_EMIT activeCountChanged();
    const int id = m_records.last().id;
    pump();
    return id;
}

void JobQueue::changed(int row, const QList<int> &roles)
{
    Q_EMIT dataChanged(index(row), index(row), roles);
    Q_EMIT jobChanged(m_records.at(row).id);
}

QVariantMap JobQueue::job(int id) const
{
    const int row = rowOf(id);
    if (row < 0) {
        return {};
    }
    const QModelIndex idx = index(row);
    QVariantMap m;
    const QHash<int, QByteArray> names = roleNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        m.insert(QString::fromLatin1(it.value()), data(idx, it.key()));
    }
    return m;
}

bool JobQueue::waitingFor(const Record &r) const
{
    if (r.after <= 0) {
        return false;
    }
    const int row = rowOf(r.after);
    // A job that is no longer listed (cleared) is over.
    return row >= 0 && (m_records.at(row).state == Queued || m_records.at(row).state == Running);
}

void JobQueue::pump()
{
    for (int i = 0; i < m_records.size(); ++i) {
        Record &r = m_records[i];
        if (r.state == Queued && !m_busyGroups.contains(group(r.source)) && !waitingFor(r)) {
            start(i);
        }
    }
}

void JobQueue::start(int row)
{
    Record &r = m_records[row];
    const int id = r.id;
    Job *job = r.factory ? r.factory() : nullptr;
    r.factory = nullptr;
    if (!job) {
        r.state = Failed;
        r.summary = tr("Could not create the job");
        r.finished = QDateTime::currentDateTime();
        changed(row);
        finishRecord(id, false);
        return;
    }
    job->setParent(this);
    r.job = job;
    r.state = Running;
    r.started = QDateTime::currentDateTime();
    m_busyGroups.insert(group(r.source));
    changed(row);

    connect(job, &Job::logLine, this, [this, id](const QString &line) {
        const int rr = rowOf(id);
        if (rr < 0) {
            return;
        }
        QStringList &log = m_records[rr].log;
        log << line;
        if (log.size() > MaxLogLines) {
            log.removeFirst();
        }
        changed(rr, {LogRole});
    });
    connect(job, &Job::status, this, [this, id](const QVariantMap &s) {
        const int rr = rowOf(id);
        if (rr >= 0) {
            m_records[rr].status = s;
            changed(rr, {StatusRole});
        }
    });
    connect(job, &Job::progress, this, [this, id](int p) {
        const int rr = rowOf(id);
        if (rr >= 0) {
            m_records[rr].progress = p;
            changed(rr, {ProgressRole});
        }
    });
    connect(job, &Job::finished, this, [this, id](bool ok) { finishRecord(id, ok); });
    job->start();
}

void JobQueue::finishRecord(int id, bool ok)
{
    const int row = rowOf(id);
    if (row < 0) {
        return;
    }
    Record &r = m_records[row];
    r.status.clear();                              // a finished job is no longer "downloading"
    if (r.state == Running || r.state == Failed) { // Failed: the factory could not even build the job
        if (r.job) {
            r.summary = r.job->summary();
            if (r.state == Running && !ok && r.job->cancelRequested()) {
                r.state = Cancelled;
            } else {
                r.state = ok ? Succeeded : Failed;
            }
        } else {
            r.state = ok ? Succeeded : Failed;
        }
        r.finished = QDateTime::currentDateTime();
        if (ok) {
            r.progress = 100;
        }
    }
    m_busyGroups.remove(group(r.source));
    if (r.job) {
        r.job->deleteLater();
        r.job = nullptr;
    }
    --m_active;
    Q_EMIT activeCountChanged();
    changed(row);
    persist(r);
    const QString title = r.title, summary = r.summary;
    const bool success = r.state == Succeeded;
    if (m_notifier) {
        m_notifier(title, success, summary);
    }
    Q_EMIT jobFinished(id, success, title, summary);
    pump();
}

void JobQueue::cancel(int id)
{
    const int row = rowOf(id);
    if (row < 0) {
        return;
    }
    Record &r = m_records[row];
    if (r.state == Queued) {
        r.state = Cancelled;
        r.summary = tr("Cancelled before it started");
        r.finished = QDateTime::currentDateTime();
        r.factory = nullptr;
        --m_active;
        Q_EMIT activeCountChanged();
        changed(row);
        persist(r);
        // Whoever waits for this job (a follow-up notice, say) hears that it ended too.
        const QString title = r.title, summary = r.summary;
        Q_EMIT jobFinished(id, false, title, summary);
        pump(); // whatever was waiting for this one need not wait any more
    } else if (r.state == Running && r.job) {
        r.job->cancel();
    }
}

void JobQueue::clearFinished()
{
    for (int i = int(m_records.size()) - 1; i >= 0; --i) {
        if (m_records.at(i).state != Queued && m_records.at(i).state != Running) {
            beginRemoveRows({}, i, i);
            m_records.removeAt(i);
            endRemoveRows();
        }
    }
}

QVariant JobQueue::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const Record &r = m_records.at(index.row());
    switch (role) {
    case IdRole:
        return r.id;
    case Qt::DisplayRole:
    case TitleRole:
        return r.title;
    case SourceNameRole:
        return sourceName(r.source);
    case StateRole:
        return int(r.state);
    case StateNameRole:
        return stateName(r.state);
    case ProgressRole:
        return r.progress;
    case StartedRole:
        return r.started.isValid() ? QLocale().toString(r.started, QLocale::ShortFormat) : QString();
    case FinishedRole:
        return r.finished.isValid() ? QLocale().toString(r.finished, QLocale::ShortFormat) : QString();
    case SummaryRole:
        return r.summary;
    case LogRole: {
        QStringList lines = r.commands.isEmpty()
                                ? QStringList()
                                : QStringList{tr("Equivalent command:")} + r.commands + QStringList{QString()};
        return (lines + r.log).join(QLatin1Char('\n'));
    }
    case ActiveRole:
        return r.state == Queued || r.state == Running;
    case StatusRole:
        return r.status;
    case StartedMsRole:
        return r.started.isValid() ? double(r.started.toMSecsSinceEpoch()) : 0.0;
    }
    return {};
}

QHash<int, QByteArray> JobQueue::roleNames() const
{
    return {{IdRole, "jobId"},
            {TitleRole, "title"},
            {SourceNameRole, "sourceName"},
            {StateRole, "state"},
            {StateNameRole, "stateName"},
            {ProgressRole, "progress"},
            {StartedRole, "started"},
            {FinishedRole, "finished"},
            {SummaryRole, "summary"},
            {LogRole, "log"},
            {ActiveRole, "active"},
            {StatusRole, "status"},
            {StartedMsRole, "startedMs"}};
}
} // namespace Wrangler

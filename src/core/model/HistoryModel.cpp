// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/HistoryModel.h"

#include <QFutureWatcher>
#include <QLocale>
#include <QtConcurrent>

namespace Wrangler
{
HistoryModel::HistoryModel(QObject *parent) : QAbstractListModel(parent) {}

void HistoryModel::reload()
{
    if (m_loading) {
        return;
    }
    m_loading = true;
    Q_EMIT loadingChanged();
    auto *w = new QFutureWatcher<QList<HistoryEntry>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        beginResetModel();
        m_all = w->result();
        w->deleteLater();
        m_visible.clear();
        for (int i = 0; i < m_all.size(); ++i) {
            m_visible.append(i);
        }
        endResetModel();
        m_loading = false;
        refilter();
        Q_EMIT loadingChanged();
        Q_EMIT loaded();
    });
    w->setFuture(QtConcurrent::run([s = m_sources] {
        QList<QList<HistoryEntry>> parts;
        if (s.pacman) {
            parts << readPacmanLog(s.pacmanLog, s.maxPacmanEntries);
        }
        if (s.flatpak) {
            parts << readFlatpakHistory();
        }
        if (s.snap) {
            parts << readSnapChanges(s.snapSocket);
        }
        return mergeHistory(parts);
    }));
}

QDateTime HistoryModel::lastUpgrade() const
{
    for (const HistoryEntry &e : m_all) { // newest first
        if (e.source == Source::Native && e.action == QLatin1String("upgrade")) {
            return e.time;
        }
    }
    return {};
}

QString HistoryModel::changeText(const HistoryEntry &e)
{
    if (e.action == QLatin1String("upgrade") || e.action == QLatin1String("downgrade")) {
        return e.from.isEmpty() ? e.to : QStringLiteral("%1 → %2").arg(e.from, e.to);
    }
    return e.action == QLatin1String("remove") ? e.from : e.to;
}

void HistoryModel::refilter()
{
    beginResetModel();
    m_visible.clear();
    for (int i = 0; i < m_all.size(); ++i) {
        const HistoryEntry &e = m_all.at(i);
        if (!(m_mask & (1 << int(e.source == Source::Aur ? Source::Native : e.source)))) {
            continue;
        }
        if (!m_action.isEmpty() && e.action != m_action) {
            continue;
        }
        if (!m_text.isEmpty() && !e.name.contains(m_text, Qt::CaseInsensitive) &&
            !e.detail.contains(m_text, Qt::CaseInsensitive)) {
            continue;
        }
        m_visible.append(i);
    }
    endResetModel();
    Q_EMIT countChanged();
}

void HistoryModel::setText(const QString &t)
{
    if (m_text != t) {
        m_text = t;
        Q_EMIT filterChanged();
        refilter();
    }
}

void HistoryModel::setSourceMask(int m)
{
    if (m_mask != m) {
        m_mask = m;
        Q_EMIT filterChanged();
        refilter();
    }
}

void HistoryModel::setAction(const QString &a)
{
    if (m_action != a) {
        m_action = a;
        Q_EMIT filterChanged();
        refilter();
    }
}

QVariant HistoryModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const HistoryEntry &e = m_all.at(m_visible.at(index.row()));
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return e.name;
    case TimeRole:
        return QLocale().toString(e.time.toLocalTime(), QLocale::ShortFormat);
    case IsoTimeRole:
        return e.time.toString(Qt::ISODate);
    case SourceRole:
        return int(e.source);
    case SourceNameRole:
        return sourceName(e.source);
    case ActionRole:
        return e.action;
    case ChangeRole:
        return changeText(e);
    case DetailRole:
        return e.detail;
    }
    return {};
}

QHash<int, QByteArray> HistoryModel::roleNames() const
{
    return {{TimeRole, "time"},   {IsoTimeRole, "isoTime"}, {SourceRole, "source"}, {SourceNameRole, "sourceName"},
            {ActionRole, "verb"}, {NameRole, "name"},       {ChangeRole, "change"}, {DetailRole, "detail"}};
}

QVariantList HistoryModel::entriesFor(int source, const QString &name, int limit) const
{
    QVariantList out;
    const bool pacmanLike = source == int(Source::Native) || source == int(Source::Aur);
    for (const HistoryEntry &e : m_all) {
        const bool sameSource = pacmanLike ? e.source == Source::Native : int(e.source) == source;
        if (!sameSource || e.name != name) {
            continue;
        }
        out.append(QVariantMap{{QStringLiteral("time"), QLocale().toString(e.time.toLocalTime(), QLocale::ShortFormat)},
                               {QStringLiteral("action"), e.action},
                               {QStringLiteral("change"), changeText(e)},
                               {QStringLiteral("detail"), e.detail}});
        if (out.size() >= limit) {
            break;
        }
    }
    return out;
}
} // namespace Wrangler

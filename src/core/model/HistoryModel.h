// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "history/HistoryEntry.h"

#include <QAbstractListModel>
#include <QVariantList>

namespace Wrangler
{
// One timeline of what changed on the system, merged from pacman.log, `flatpak history` and snapd's changes.
class HistoryModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY filterChanged)
    Q_PROPERTY(int sourceMask READ sourceMask WRITE setSourceMask NOTIFY filterChanged)
    Q_PROPERTY(QString action READ action WRITE setAction NOTIFY filterChanged) // "" = every kind
  public:
    enum Role {
        TimeRole = Qt::UserRole + 1,
        IsoTimeRole,
        SourceRole,
        SourceNameRole,
        ActionRole,
        NameRole,
        ChangeRole,
        DetailRole
    };
    struct Sources {
        QString pacmanLog = QStringLiteral("/var/log/pacman.log");
        QString snapSocket = QStringLiteral("/run/snapd.socket");
        bool flatpak = true;
        bool snap = true;
        bool pacman = true;
        int maxPacmanEntries = 20000;
    };

    explicit HistoryModel(QObject *parent = nullptr);
    void setSources(const Sources &s) { m_sources = s; }

    Q_INVOKABLE void reload();
    // The most recent full or partial upgrade pacman logged, for "news since your last update".
    QDateTime lastUpgrade() const;
    // Newest events for one item: native package name, Flatpak application id, or snap name.
    Q_INVOKABLE QVariantList entriesFor(int source, const QString &name, int limit = 60) const;

    int count() const { return int(m_visible.size()); }
    bool loading() const { return m_loading; }
    QString text() const { return m_text; }
    void setText(const QString &t);
    int sourceMask() const { return m_mask; }
    void setSourceMask(int m);
    QString action() const { return m_action; }
    void setAction(const QString &a);

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_visible.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    QList<HistoryEntry> allEntries() const { return m_all; }

  Q_SIGNALS:
    void countChanged();
    void loadingChanged();
    void filterChanged();
    void loaded();

  private:
    void refilter();
    static QString changeText(const HistoryEntry &e);

    Sources m_sources;
    QList<HistoryEntry> m_all;
    QList<int> m_visible; // indexes into m_all
    bool m_loading = false;
    QString m_text, m_action;
    int m_mask = 0xFFFF;
};
} // namespace Wrangler

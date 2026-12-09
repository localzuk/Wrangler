// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "games/GameScanner.h"
#include "helper/AlpmOps.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "jobs/PendingWork.h"
#include "model/HistoryModel.h"
#include "model/Preferences.h"
#include "updates/NewsFeed.h"

#include <QObject>
#include <QVariantMap>

namespace Wrangler
{
// Finds what can be updated in every source, shows it as one preview, and queues the updates. pacman is never
// offered piecemeal: Arch does not support partial upgrades, so it is the whole system or nothing.
class UpdateController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY summaryChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(int updateCount READ updateCount NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList news READ news NOTIFY newsChanged)
    Q_PROPERTY(bool newsChecking READ newsChecking NOTIFY newsChanged)
    Q_PROPERTY(QStringList newsErrors READ newsErrors NOTIFY newsChanged)
    Q_PROPERTY(bool dryRun READ dryRun CONSTANT)
    Q_PROPERTY(bool helperInstalled READ helperInstalled CONSTANT)
  public:
    UpdateController(JobQueue *queue, const Executors &executors, Preferences *prefs, HistoryModel *history,
                     QObject *parent = nullptr);

    // Tests point these at scratch roots and fake services.
    void setNativeContext(const Alpm::Context &ctx);
    void setSnapSocket(const QString &path) { m_snapSocket = path; }
    // Pretends the last check offered these Flatpak items (key -> ref), so updateAll can be tested without Flatpak.
    void setOfferedFlatpaks(const QHash<QString, FlatpakRefId> &offered) { m_flatpak = offered; }
    void setAurBase(const QString &base) { m_aurBase = base; }
    void setNewsFeeds(const QList<NewsClient::Feed> &feeds) { m_feeds = feeds; }
    // Where to look for Steam's records of waiting updates. Empty (the default) means not looking: tests and demos
    // must not read the real home folder.
    void setGamePaths(const GamePaths &paths) { m_gamePaths = paths; }

    QVariantMap summary() const { return m_summary; }
    bool checking() const { return m_checking; }
    int updateCount() const { return m_count; }
    QVariantList news() const { return m_news; }
    bool newsChecking() const { return m_newsChecking; }
    QStringList newsErrors() const { return m_newsErrors; }
    bool dryRun() const { return m_exec.mode() == Executors::DryRun; }
    bool helperInstalled() const;

    // Looks at what is out of date right now. Reads the package databases as they are; use refreshDatabases() to
    // download newer ones first.
    Q_INVOKABLE void check();
    // Downloads fresh pacman databases, then checks again.
    Q_INVOKABLE int refreshDatabases();
    // Queues the updates. `flatpakKeys` / `snapNames` are the selected rows of the last summary. Returns how many jobs.
    // The job id of the most recent task updateAll queued (0 if none), so the window can follow it.
    Q_INVOKABLE int lastJobId() const { return m_lastJobId; }
    // `takeOver`: the user agreed that installed packages a new one takes over from (the summary's native
    // "takeovers") are removed in the same update. Without it they stay, and pacman will most likely stop on them.
    Q_INVOKABLE int updateAll(bool native, const QStringList &flatpakKeys, const QStringList &snapNames,
                              bool takeOver = false);
    Q_INVOKABLE void checkNews();

  Q_SIGNALS:
    void summaryChanged();
    void checkingChanged();
    void newsChanged();
    void notice(const QString &message);
    // A system update that changed the kernel, systemd, glibc, a driver or the like finished.
    void restartAdvised();
    void checked(int updateCount);

  private:
    int m_lastJobId = 0;
    bool m_checkAgain = false; // a job ended during a check
    struct Result {
        QVariantMap summary;
        QStringList nativeNames;
        QStringList takeOver;                 // installed packages a new one takes over from
        QHash<QString, FlatpakRefId> flatpak; // key -> ref
        QStringList snaps;
        bool rebootAdvised = false;
    };
    Result compute() const;
    Alpm::Context nativeContext() const;
    void rebuildNews(); // recomputes "recent" against the latest known upgrade time

    JobQueue *m_queue;
    Executors m_exec;
    Preferences *m_prefs;
    HistoryModel *m_history;
    QVariantMap m_summary;
    QStringList m_nativeNames;
    QStringList m_takeOver;
    QHash<QString, FlatpakRefId> m_flatpak;
    QStringList m_snaps;
    bool m_rebootAdvised = false;
    bool m_checking = false;
    int m_count = 0;
    GamePaths m_gamePaths;
    QString m_snapSocket = QStringLiteral("/run/snapd.socket");
    QString m_aurBase = QStringLiteral("https://aur.archlinux.org");
    bool m_hasNativeOverride = false;
    Alpm::Context m_nativeOverride;
    QList<NewsClient::Feed> m_feeds;
    NewsClient m_newsClient;
    QList<NewsItem> m_rawNews;
    QVariantList m_news;
    QStringList m_newsErrors;
    bool m_newsChecking = false;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

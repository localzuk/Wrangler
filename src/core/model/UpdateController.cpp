// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/UpdateController.h"

#include "aur/AurRpc.h"
#include "backends/flatpak/FlatpakOps.h"
#include "backends/snap/SnapOps.h"
#include "jobs/KAuthJob.h"

#include <QFutureWatcher>
#include <QLocale>
#include <QMutex>
#include <QStandardPaths>
#include <QtConcurrent>
#include <utility>

namespace Wrangler
{
UpdateController::UpdateController(JobQueue *queue, const Executors &executors, Preferences *prefs,
                                   HistoryModel *history, QObject *parent)
    : QObject(parent), m_queue(queue), m_exec(executors), m_prefs(prefs), m_history(history),
      m_feeds(NewsClient::defaultFeeds())
{
    connect(&m_newsClient, &NewsClient::fetched, this, [this](const QList<NewsItem> &items, const QStringList &errors) {
        m_rawNews = items;
        m_newsErrors = errors;
        m_newsChecking = false;
        rebuildNews();
    });
    // The history loads on its own schedule; once it has, "since your last update" can be answered properly.
    if (m_history) {
        connect(m_history, &HistoryModel::loaded, this, [this] {
            if (!m_rawNews.isEmpty()) {
                rebuildNews();
            }
        });
    }
    // After any job, what is out of date has changed.
    connect(m_queue, &JobQueue::jobFinished, this, [this] { check(); });
}

void UpdateController::rebuildNews()
{
    // "New" means newer than the last time the system was upgraded; with no history, the last month.
    QDateTime since = m_history ? m_history->lastUpgrade() : QDateTime();
    if (!since.isValid()) {
        since = QDateTime::currentDateTime().addDays(-30);
    }
    m_news.clear();
    for (const NewsItem &n : std::as_const(m_rawNews)) {
        m_news.append(QVariantMap{
            {QStringLiteral("source"), n.source},
            {QStringLiteral("title"), n.title},
            {QStringLiteral("link"), n.link},
            {QStringLiteral("summary"), n.summary},
            {QStringLiteral("date"),
             n.date.isValid() ? QLocale().toString(n.date.toLocalTime().date(), QLocale::ShortFormat) : QString()},
            {QStringLiteral("manual"), n.manualIntervention},
            {QStringLiteral("recent"), n.date.isValid() && n.date > since}});
    }
    Q_EMIT newsChanged();
}

bool UpdateController::helperInstalled() const
{
    return m_exec.mode() != Executors::Real || KAuthJob::helperInstalled();
}

void UpdateController::setNativeContext(const Alpm::Context &ctx)
{
    m_hasNativeOverride = true;
    m_nativeOverride = ctx;
}

Alpm::Context UpdateController::nativeContext() const
{
    if (m_hasNativeOverride) {
        return m_nativeOverride;
    }
    static QMutex mutex;
    static Alpm::Context cached;
    static bool loaded = false;
    QMutexLocker lock(&mutex);
    if (!loaded) {
        loaded = Alpm::loadFromPacmanConf(cached);
    }
    return cached;
}

UpdateController::Result UpdateController::compute() const
{
    Result r;
    QVariantMap s;
    const QStringList enabled = m_prefs->enabledSources();
    qint64 download = 0;
    int count = 0;

    // ---- pacman: the whole system
    QVariantMap nat{{QStringLiteral("enabled"), enabled.contains(QStringLiteral("Native"))}};
    if (enabled.contains(QStringLiteral("Native"))) {
        // Look at the newest lists, not just the ones on disk: a refresh into a private copy needs no password, and
        // is what makes this agree with `checkupdates`. Tests pass their own context and keep it as it is.
        Alpm::Plan p;
        QString listNote;
        if (!m_hasNativeOverride) {
            const QString dir =
                QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/checkdb");
            const Alpm::Result fresh = Alpm::refreshPrivateCopy(nativeContext(), dir);
            if (fresh.ok) {
                p = Alpm::planUpgradeIn(nativeContext(), dir);
            } else {
                p = Alpm::planUpgrade(nativeContext());
                listNote = tr("Could not download the newest package lists (%1), so this is what the lists already on "
                              "disk say and may be out of date.")
                               .arg(fresh.error);
            }
        } else {
            p = Alpm::planUpgrade(nativeContext());
        }
        if (!listNote.isEmpty()) {
            p.warnings.prepend(listNote);
        }
        nat[QStringLiteral("ok")] = p.ok;
        nat[QStringLiteral("error")] = p.error;
        if (p.ok) {
            QVariantList items;
            for (const auto &c : p.upgrade) {
                items.append(QVariantMap{{QStringLiteral("name"), c.name},
                                         {QStringLiteral("old"), c.oldVersion},
                                         {QStringLiteral("new"), c.version},
                                         {QStringLiteral("download"), c.downloadSize},
                                         {QStringLiteral("size"), c.installedSize}});
            }
            for (const auto &c : p.install) { // a new dependency pulled in by an upgrade
                items.append(QVariantMap{{QStringLiteral("name"), c.name},
                                         {QStringLiteral("old"), QString()},
                                         {QStringLiteral("new"), c.version},
                                         {QStringLiteral("download"), c.downloadSize},
                                         {QStringLiteral("size"), c.installedSize}});
            }
            nat[QStringLiteral("items")] = items;
            nat[QStringLiteral("count")] = int(items.size());
            nat[QStringLiteral("downloadBytes")] = p.downloadBytes;
            nat[QStringLiteral("deltaBytes")] = p.installDeltaBytes;
            nat[QStringLiteral("heldBack")] = p.heldBack;
            nat[QStringLiteral("rebootAdvised")] = p.rebootAdvised;
            nat[QStringLiteral("warnings")] = p.warnings;
            // A new package takes over from installed ones that pacman would leave in place: one row per new package.
            QVariantList takeovers;
            QStringList takers;
            for (const Alpm::Plan::Takeover &t : p.takeovers) {
                if (!takers.contains(t.by)) {
                    takers << t.by;
                }
                r.takeOver << t.package;
            }
            for (const QString &by : std::as_const(takers)) {
                QStringList old;
                for (const Alpm::Plan::Takeover &t : p.takeovers) {
                    if (t.by == by) {
                        old << t.package;
                    }
                }
                takeovers.append(QVariantMap{{QStringLiteral("by"), by}, {QStringLiteral("packages"), old}});
            }
            nat[QStringLiteral("takeovers")] = takeovers;
            r.nativeNames = p.names();
            r.rebootAdvised = p.rebootAdvised;
            download += p.downloadBytes;
            count += int(items.size());
        }
    }
    s[QStringLiteral("native")] = nat;

    // ---- Flatpak: per item
    QVariantMap fp{{QStringLiteral("enabled"), enabled.contains(QStringLiteral("Flatpak"))}};
    if (enabled.contains(QStringLiteral("Flatpak"))) {
        const FlatpakOps::FlatpakUpdates u = FlatpakOps::pendingUpdates();
        fp[QStringLiteral("ok")] = u.ok && u.error.isEmpty();
        fp[QStringLiteral("error")] = u.error;
        QVariantList items;
        for (const auto &e : u.entries) {
            const FlatpakRefId ref = FlatpakRefId::fromItemId(e.op.ref + QLatin1Char('@') + e.installation);
            const QString key = QStringLiteral("flatpak:") + ref.itemId();
            r.flatpak.insert(key, ref);
            items.append(QVariantMap{
                {QStringLiteral("key"), key},
                {QStringLiteral("name"), ref.name},
                {QStringLiteral("detail"), e.op.type == QLatin1String("install")
                                               ? QObject::tr("new dependency")
                                               : (e.isApp ? QObject::tr("application") : QObject::tr("runtime"))},
                {QStringLiteral("download"), e.op.downloadSize},
                {QStringLiteral("selected"), true}});
            ++count;
        }
        fp[QStringLiteral("items")] = items;
        fp[QStringLiteral("downloadBytes")] = u.downloadBytes;
        download += u.downloadBytes;
    }
    s[QStringLiteral("flatpak")] = fp;

    // ---- snaps: per item
    QVariantMap sn{{QStringLiteral("enabled"), enabled.contains(QStringLiteral("Snap")) && m_prefs->allowSnapStore()}};
    if (enabled.contains(QStringLiteral("Snap")) && m_prefs->allowSnapStore()) {
        qint64 snapBytes = 0;
        QVariantList items;
        for (const SnapOps::SnapUpdate &u : SnapOps::refreshCandidates(m_snapSocket)) {
            const QString key = QStringLiteral("snap:") + u.name;
            r.snaps << u.name;
            items.append(QVariantMap{{QStringLiteral("key"), key},
                                     {QStringLiteral("name"), u.name},
                                     {QStringLiteral("old"), u.currentVersion},
                                     {QStringLiteral("new"), u.version},
                                     {QStringLiteral("download"), u.downloadSize},
                                     {QStringLiteral("selected"), true}});
            snapBytes += u.downloadSize;
            ++count;
        }
        sn[QStringLiteral("ok")] = true;
        sn[QStringLiteral("items")] = items;
        sn[QStringLiteral("downloadBytes")] = snapBytes;
        download += snapBytes;
    }
    s[QStringLiteral("snap")] = sn;

    // ---- AUR: listed, never part of "update everything": each one needs its recipe read again
    QVariantMap aur{{QStringLiteral("enabled"), m_prefs->includeAur()}};
    if (m_prefs->includeAur()) {
        QStringList names;
        QHash<QString, QString> installed;
        for (const Alpm::InstalledPackage &p : Alpm::foreignPackages(nativeContext())) {
            names << p.name;
            installed.insert(p.name, p.version);
        }
        QString err;
        QVariantList items;
        if (!names.isEmpty()) {
            for (const AurPackage &p : aurInfoBlocking(names, &err, m_aurBase)) {
                if (Alpm::versionCompare(installed.value(p.name), p.version) < 0) {
                    items.append(QVariantMap{{QStringLiteral("key"), QString(QStringLiteral("aur:") + p.name)},
                                             {QStringLiteral("name"), p.name},
                                             {QStringLiteral("old"), installed.value(p.name)},
                                             {QStringLiteral("new"), p.version},
                                             {QStringLiteral("flagged"), p.flaggedOutOfDate()},
                                             {QStringLiteral("orphaned"), p.orphaned()}});
                    ++count;
                }
            }
        }
        aur[QStringLiteral("ok")] = err.isEmpty();
        aur[QStringLiteral("error")] = err;
        aur[QStringLiteral("items")] = items;
        aur[QStringLiteral("checked")] = int(names.size());
    }
    s[QStringLiteral("aur")] = aur;

    // ---- Steam: listed, never part of "update everything". Steam updates its own games; this is what it recorded.
    QVariantMap steam{{QStringLiteral("enabled"), false}};
    if (!m_gamePaths.home.isEmpty()) {
        const QList<GameEntry> games = scanSteamGames(m_gamePaths);
        QVariantList items;
        qint64 bytes = 0;
        for (const GameEntry &g : games) {
            if (g.updateBytes < 0) {
                continue;
            }
            items.append(QVariantMap{{QStringLiteral("key"), QString(QStringLiteral("steam:") + g.id)},
                                     {QStringLiteral("id"), g.id},
                                     {QStringLiteral("name"), g.title},
                                     {QStringLiteral("bytes"), double(g.updateBytes)},
                                     {QStringLiteral("runtime"), g.runtime},
                                     {QStringLiteral("flatpak"), g.flatpak}});
            bytes += g.updateBytes;
            ++count;
        }
        steam[QStringLiteral("enabled")] = !games.isEmpty();
        steam[QStringLiteral("items")] = items;
        steam[QStringLiteral("downloadBytes")] = double(bytes);
    }
    s[QStringLiteral("steam")] = steam;

    s[QStringLiteral("total")] =
        QVariantMap{{QStringLiteral("count"), count}, {QStringLiteral("downloadBytes"), download}};
    s[QStringLiteral("checkedAt")] = QLocale().toString(QDateTime::currentDateTime(), QLocale::ShortFormat);
    r.summary = s;
    return r;
}

void UpdateController::check()
{
    if (m_checking) {
        // A job ended while a check was still running: that check may have read the state from before it, so run
        // one more as soon as it is done.
        m_checkAgain = true;
        return;
    }
    m_checking = true;
    Q_EMIT checkingChanged();
    auto *w = new QFutureWatcher<Result>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        const Result r = w->result();
        w->deleteLater();
        m_summary = r.summary;
        m_nativeNames = r.nativeNames;
        m_takeOver = r.takeOver;
        m_flatpak = r.flatpak;
        m_snaps = r.snaps;
        m_rebootAdvised = r.rebootAdvised;
        m_count = r.summary.value(QStringLiteral("total")).toMap().value(QStringLiteral("count")).toInt();
        m_checking = false;
        Q_EMIT checkingChanged();
        Q_EMIT summaryChanged();
        Q_EMIT checked(m_count);
        if (std::exchange(m_checkAgain, false)) {
            check();
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run([this] { return compute(); })));
}

int UpdateController::refreshDatabases()
{
    const Executors ex = m_exec;
    return m_queue->enqueue(tr("Refresh package databases"), Source::Native, [ex] { return ex.refreshDatabases(); },
                            {QStringLiteral("pacman -Sy")});
}

int UpdateController::updateAll(bool native, const QStringList &flatpakKeys, const QStringList &snapNames,
                                bool takeOver)
{
    const Executors ex = m_exec;
    int queued = 0;
    m_lastJobId = 0;
    // What was ticked, split by who can update it without a second password: system-wide Flatpak items go with the
    // pacman update in one privileged call; a user's own Flatpaks, and any other Flatpak installation, are done as
    // the user in their own task.
    QStringList systemFlatpaks;
    QList<FlatpakRefId> otherFlatpaks;
    for (const QString &k : flatpakKeys) {
        if (!m_flatpak.contains(k)) { // only what the last check offered
            continue;
        }
        const FlatpakRefId r = m_flatpak.value(k);
        if (r.installation == QLatin1String("system") || r.installation == QLatin1String("default")) {
            systemFlatpaks << r.full();
        } else {
            otherFlatpaks << r;
        }
    }
    // Snap goes first. Its refresh and the pacman/Flatpak update each ask for a password, and two password windows at
    // once leave one of them unanswered; so the privileged update waits until the snaps are done.
    int snapJob = 0;
    QStringList names;
    for (const QString &k : snapNames) {
        const QString n = k.startsWith(QLatin1String("snap:")) ? k.mid(5) : k;
        if (m_snaps.contains(n)) {
            names << n;
        }
    }
    if (!names.isEmpty()) {
        snapJob = m_queue->enqueue(
            tr("Refresh %n snap(s)", nullptr, int(names.size())), Source::Snap,
            [ex, names] { return ex.refreshSnaps(names); }, SnapOps::refreshCommandLines(names));
        ++queued;
    }
    const QStringList expected = (native && !m_nativeNames.isEmpty()) ? m_nativeNames : QStringList();
    const QStringList removals = (takeOver && !expected.isEmpty()) ? m_takeOver : QStringList();
    if (!expected.isEmpty() || !systemFlatpaks.isEmpty()) {
        const bool reboot = !expected.isEmpty() && m_rebootAdvised;
        QStringList commands;
        if (!expected.isEmpty()) {
            commands << QStringLiteral("pacman -Sy");
            if (!removals.isEmpty()) {
                commands << QStringLiteral("pacman -Rdd %1   # in the same transaction as the upgrade")
                                .arg(removals.join(QLatin1Char(' ')));
            }
            commands << QStringLiteral("pacman -Su");
        }
        if (!systemFlatpaks.isEmpty()) {
            commands << QStringLiteral("flatpak update --system -y %1").arg(systemFlatpaks.join(QLatin1Char(' ')));
        }
        const QString title =
            expected.isEmpty()
                ? tr("Update %n Flatpak item(s)", nullptr, int(systemFlatpaks.size()))
                : (systemFlatpaks.isEmpty()
                       ? tr("Update the system (%n package(s))", nullptr, int(expected.size()))
                       : tr("Update the system (%n package(s)) and %1 Flatpak item(s)", nullptr, int(expected.size()))
                             .arg(systemFlatpaks.size()));
        // One task, one privileged call, one password. The check used its own, newer copy of the package lists; the
        // update starts from the system's, so the helper refreshes those first and then upgrades exactly what was
        // shown.
        const int id = m_queue->enqueue(
            title, expected.isEmpty() ? Source::Flatpak : Source::Native,
            [ex, expected, systemFlatpaks, removals] { return ex.updateSystem(expected, systemFlatpaks, removals); },
            commands, snapJob);
        ++queued;
        m_lastJobId = id;
        if (reboot) {
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(m_queue, &JobQueue::jobFinished, this,
                            [this, conn, id](int done, bool ok, const QString &, const QString &) {
                                if (done == id) {
                                    disconnect(*conn);
                                    if (ok) {
                                        Q_EMIT restartAdvised();
                                    }
                                }
                            });
        }
    }
    if (!otherFlatpaks.isEmpty()) { // as the user: no password, so no need to wait for the snaps
        const QList<FlatpakRefId> refs = otherFlatpaks;
        m_lastJobId = m_queue->enqueue(
            tr("Update %n Flatpak item(s)", nullptr, int(refs.size())), Source::Flatpak,
            [ex, refs] { return ex.updateFlatpaks(refs); }, FlatpakOps::updateCommandLines(refs));
        ++queued;
    }
    if (snapJob != 0) {
        m_lastJobId = snapJob;
    }
    return queued;
}

void UpdateController::checkNews()
{
    if (!m_prefs->checkNews()) {
        Q_EMIT notice(tr("Reading the distribution news is switched off in Settings."));
        return;
    }
    if (m_newsChecking) {
        return;
    }
    m_newsChecking = true;
    Q_EMIT newsChanged();
    m_newsClient.fetch(m_feeds);
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImageController.h"

#include "backends/appimage/AppImageBackend.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QUrl>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
QVariantMap itemMap(const Item &i)
{
    return {{QStringLiteral("path"), i.path},           {QStringLiteral("name"), i.name},
            {QStringLiteral("version"), i.version},     {QStringLiteral("summary"), i.summary},
            {QStringLiteral("size"), i.installedSize},  {QStringLiteral("icon"), i.icon},
            {QStringLiteral("duplicate"), i.duplicate}, {QStringLiteral("duplicateNote"), i.duplicateNote},
            {QStringLiteral("folder"), i.origin}};
}
} // namespace

AppImageController::AppImageController(const AppImagePaths &paths, QObject *parent)
    : QObject(parent), m_paths(paths), m_manager(paths), m_updater(m_manager)
{
    connect(&m_updater, &AppImageUpdater::checked, this, [this](const QString &path, const UpdateCheck &c) {
        m_checks.insert(path, c);
        Q_EMIT updateChecked(
            path, {{QStringLiteral("ok"), c.ok},
                   {QStringLiteral("available"), c.available},
                   {QStringLiteral("latestName"), c.latestName},
                   {QStringLiteral("label"),
                    AppImageUpdater::isCurseForge(path)
                        ? (c.downloadUrl.startsWith(QLatin1String("file:"))
                               ? tr("version %1").arg(c.tag)
                               : (c.tag.isEmpty() ? tr("the latest download") : tr("the download of %1").arg(c.tag)))
                        : c.latestName},
                   {QStringLiteral("tag"), c.tag},
                   {QStringLiteral("error"), c.error},
                   {QStringLiteral("note"), c.note}});
    });
    connect(&m_updater, &AppImageUpdater::progress, this, [this](const QString &path, qint64 got, qint64 total) {
        Q_EMIT updateProgress(path, double(got), double(total));
    });
    connect(&m_updater, &AppImageUpdater::updated, this, [this](const QString &path, const OpResult &r) {
        --m_busy;
        Q_EMIT busyChanged();
        Q_EMIT operationFinished(QStringLiteral("update"), r.ok, r.message, r.ok ? r.path : path);
        if (r.ok) {
            refresh();
            Q_EMIT changed();
            bump();
        }
    });
}

void AppImageController::bump()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

void AppImageController::run(const QString &operation, std::function<OpResult()> work, bool inventoryChanged)
{
    ++m_busy;
    Q_EMIT busyChanged();
    auto *w = new QFutureWatcher<OpResult>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, operation, inventoryChanged] {
        const OpResult r = w->result();
        w->deleteLater();
        --m_busy;
        Q_EMIT busyChanged();
        Q_EMIT operationFinished(operation, r.ok, r.message, r.path);
        bump();
        if (inventoryChanged) {
            refresh();
            Q_EMIT changed();
        }
    });
    w->setFuture(m_work.track(QtConcurrent::run(std::move(work)))); // file operations finish even on quit
}

void AppImageController::refresh()
{
    struct Scan {
        QVariantList items, suggestions;
    };
    auto *w = new QFutureWatcher<Scan>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        const Scan s = w->result();
        w->deleteLater();
        m_items = s.items;
        m_suggestions = s.suggestions;
        Q_EMIT itemsChanged();
    });
    w->setFuture(QtConcurrent::run([paths = m_paths, mgr = m_manager] {
        Scan out;
        AppImageBackend backend(paths.scanFolders, paths.cacheFile);
        const QString lib = QDir(paths.library).absolutePath();
        const Inventory inv = backend.readInventory();
        for (const Item &i : inv.items) {
            QVariantMap m = itemMap(i);
            const bool inLibrary = QFileInfo(i.path).absolutePath() == lib ||
                                   QFileInfo(i.path).absolutePath().startsWith(lib + QLatin1Char('/'));
            if (inLibrary) {
                out.items.append(m);
            } else {
                // A stray that is already in the library byte-for-byte can simply be dropped.
                m.insert(QStringLiteral("identicalInLibrary"), mgr.identicalInLibrary(i.path));
                out.suggestions.append(m);
            }
        }
        return out;
    }));
}

void AppImageController::checkHealth()
{
    auto *w = new QFutureWatcher<QList<HealthIssue>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        m_issueList = w->result();
        w->deleteLater();
        m_issues.clear();
        for (const HealthIssue &i : std::as_const(m_issueList)) {
            m_issues.append(QVariantMap{{QStringLiteral("kind"), int(i.kind)},
                                        {QStringLiteral("path"), i.path},
                                        {QStringLiteral("message"), i.message},
                                        {QStringLiteral("managed"), i.managed}});
        }
        Q_EMIT issuesChanged();
    });
    w->setFuture(QtConcurrent::run([mgr = m_manager] { return mgr.healthCheck(); }));
}

namespace
{
QString localPath(const QString &folder)
{
    const QUrl u(folder);
    return u.isLocalFile() ? u.toLocalFile() : folder;
}
} // namespace

QVariantMap AppImageController::planLibraryChange(const QString &folder) const
{
    const LibraryMovePlan p = m_manager.planLibraryMove(localPath(folder));
    return {{QStringLiteral("ok"), p.ok},           {QStringLiteral("error"), p.error},
            {QStringLiteral("folder"), p.folder},   {QStringLiteral("count"), int(p.files.size())},
            {QStringLiteral("bytes"), p.bytes},     {QStringLiteral("names"), p.files},
            {QStringLiteral("clashes"), p.clashes}, {QStringLiteral("sameVolume"), p.sameVolume}};
}

void AppImageController::changeLibrary(const QString &folder, bool moveExisting)
{
    ++m_busy;
    Q_EMIT busyChanged();
    auto *w = new QFutureWatcher<OpResult>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        const OpResult r = w->result();
        w->deleteLater();
        if (r.ok) {
            // Pick up what the worker saved, for this controller and its manager.
            m_paths.applyConfig();
            m_manager.setPaths(m_paths);
            Q_EMIT libraryChanged();
        }
        --m_busy;
        Q_EMIT busyChanged();
        Q_EMIT operationFinished(QStringLiteral("library"), r.ok, r.message, r.path);
        bump();
        refresh();
        Q_EMIT changed();
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, mgr = m_manager, path = localPath(folder), moveExisting] {
        return mgr.changeLibrary(path, moveExisting, [this](int done, int total, const QString &name) {
            QMetaObject::invokeMethod(
                this, [this, done, total, name] { Q_EMIT libraryMoveProgress(done, total, name); },
                Qt::QueuedConnection);
        });
    })));
}

void AppImageController::importFile(const QString &path, bool move)
{
    run(QStringLiteral("import"), [mgr = m_manager, path, move] {
        const ImportResult r = mgr.importFile(path, move);
        OpResult o;
        o.path = r.path;
        switch (r.status) {
        case ImportResult::Imported:
            o.ok = true;
            o.message = QObject::tr("Imported into %1").arg(QFileInfo(r.path).absolutePath());
            break;
        case ImportResult::AlreadyInLibrary:
            o.ok = true;
            o.message = QObject::tr("An identical copy is already in your library");
            break;
        case ImportResult::Failed:
            o.message = r.error;
            break;
        }
        return o;
    });
}

void AppImageController::importAndAddToMenu(const QString &path)
{
    run(QStringLiteral("import"), [mgr = m_manager, path] {
        const ImportResult r = mgr.importFile(path, true);
        OpResult o;
        if (r.status == ImportResult::Failed) {
            o.message = r.error;
            return o;
        }
        o = mgr.addToMenu(r.path);
        o.path = r.path;
        if (o.ok) {
            o.message = QObject::tr("Imported and added to the application menu");
        }
        return o;
    });
}

bool AppImageController::discardDuplicate(const QString &path)
{
    // Only strays inside the scanned folders, and only real AppImages: this is not a general delete.
    const QFileInfo fi(path);
    bool inScanned = false;
    for (const QString &f : m_paths.scanFolders) {
        inScanned = inScanned || fi.absolutePath().startsWith(QDir(f).absolutePath());
    }
    if (!inScanned || !m_manager.isAppImage(path)) {
        return false;
    }
    bool ok = false;
    if (m_paths.useTrash) {
        QString out;
        ok = QFile::moveToTrash(path, &out);
    } else {
        ok = QFile::remove(path);
    }
    if (ok) {
        refresh();
        Q_EMIT changed();
    }
    return ok;
}

namespace
{
QVariantMap stateMap(const AppImageManager &mgr, const QString &path)
{
    const IntegrationState s = mgr.state(path);
    const AppSettings a = mgr.settings(path);
    return {{QStringLiteral("inMenu"), s.inMenu},
            {QStringLiteral("hasShortcut"), s.hasShortcut},
            {QStringLiteral("autostart"), s.autostart},
            {QStringLiteral("executable"), s.executable},
            {QStringLiteral("args"), a.args},
            {QStringLiteral("env"), a.env.join(QLatin1Char('\n'))},
            {QStringLiteral("firejail"), a.firejail},
            {QStringLiteral("hasPrevious"), !mgr.previousVersion(path).isEmpty()},
            {QStringLiteral("hasUpdateInfo"),
             !readUpdateInformation(path).isEmpty() || AppImageUpdater::isCurseForge(path)},
            // CurseForge downloads its own updates and applies them when it next starts: say so before it does.
            {QStringLiteral("updateWaiting"), [&path] {
                 const CurseForgePending w =
                     AppImageUpdater::isCurseForge(path) ? readCurseForgePending() : CurseForgePending();
                 return w.valid && w.size != QFileInfo(path).size() ? w.tag : QString();
             }()}};
}
} // namespace

QVariantMap AppImageController::state(const QString &path) const
{
    return stateMap(m_manager, path);
}

QVariantMap AppImageController::cachedState(const QString &path)
{
    const auto it = m_stateCache.constFind(path);
    const bool fresh = it != m_stateCache.constEnd() && it->revision == m_revision;
    if (!fresh && !m_stateLoading.contains(path)) {
        m_stateLoading.insert(path);
        const int revision = m_revision;
        auto *w = new QFutureWatcher<QVariantMap>(this);
        connect(w, &QFutureWatcherBase::finished, this, [this, w, path, revision] {
            m_stateCache.insert(path, {w->result(), revision});
            m_stateLoading.remove(path);
            w->deleteLater();
            Q_EMIT revisionChanged(); // same number: the cards read their cached state again
        });
        w->setFuture(m_work.track(QtConcurrent::run([mgr = m_manager, path] { return stateMap(mgr, path); })));
    }
    if (it == m_stateCache.constEnd()) {
        return {{QStringLiteral("loading"), true}};
    }
    return it->map; // the last answer, until the new one arrives
}

void AppImageController::requestRemovalPlan(const QString &path)
{
    auto *w = new QFutureWatcher<QVariantMap>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, path] {
        const QVariantMap plan = w->result();
        w->deleteLater();
        Q_EMIT removalPlanReady(path, plan);
    });
    w->setFuture(m_work.track(QtConcurrent::run([this, path] { return planRemoval(path); })));
}

void AppImageController::setInMenu(const QString &path, bool on)
{
    run(
        on ? QStringLiteral("menu") : QStringLiteral("menu-off"),
        [mgr = m_manager, path, on] { return on ? mgr.addToMenu(path) : mgr.removeFromMenu(path); }, false);
}

void AppImageController::setShortcut(const QString &path, bool on)
{
    run(QStringLiteral("shortcut"), [mgr = m_manager, path, on] { return mgr.setShortcut(path, on); }, false);
}

void AppImageController::setAutostart(const QString &path, bool on)
{
    run(QStringLiteral("autostart"), [mgr = m_manager, path, on] { return mgr.setAutostart(path, on); }, false);
}

void AppImageController::saveSettings(const QString &path, const QString &args, const QString &envText, bool firejail)
{
    AppSettings s;
    s.args = args.trimmed();
    for (const QString &line : envText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString t = line.trimmed();
        if (t.contains(QLatin1Char('='))) {
            s.env << t;
        }
    }
    s.firejail = firejail;
    run(QStringLiteral("settings"), [mgr = m_manager, path, s] { return mgr.setSettings(path, s); }, false);
}

void AppImageController::runOnce(const QString &path)
{
    run(QStringLiteral("run"), [mgr = m_manager, path] { return mgr.runOnce(path); }, false);
}

QVariantMap AppImageController::planRemoval(const QString &path) const
{
    const RemovalPlan p = m_manager.planRemoval(path);
    QVariantList related;
    for (const RelatedDir &d : p.related) {
        related.append(QVariantMap{
            {QStringLiteral("path"), d.path}, {QStringLiteral("size"), d.size}, {QStringLiteral("reason"), d.reason}});
    }
    return {{QStringLiteral("path"), p.path},
            {QStringLiteral("files"), p.files},
            {QStringLiteral("related"), related},
            {QStringLiteral("toTrash"), m_paths.useTrash}};
}

void AppImageController::remove(const QString &path, const QStringList &relatedChosen)
{
    run(QStringLiteral("remove"), [mgr = m_manager, path, relatedChosen] {
        // Re-plan at the moment of removal so only what is still part of the plan can be touched.
        return mgr.remove(mgr.planRemoval(path), relatedChosen);
    });
}

void AppImageController::fixIssue(const QString &path)
{
    run(
        QStringLiteral("fix"),
        [mgr = m_manager, path] {
            // Look again: the problem may be gone, or the list may have been rebuilt since it was shown.
            for (const HealthIssue &i : mgr.healthCheck()) {
                if (i.path == path) {
                    return mgr.fix(i);
                }
            }
            OpResult r;
            r.ok = true;
            r.message = QObject::tr("That problem is no longer there");
            return r;
        },
        true);
    // Re-check once the fix has run.
    connect(
        this, &AppImageController::operationFinished, this,
        [this](const QString &op, bool, const QString &, const QString &) {
            if (op == QLatin1String("fix")) {
                checkHealth();
            }
        },
        Qt::SingleShotConnection);
}

void AppImageController::fixAllIssues()
{
    // "Fix all" only touches what Wrangler made, plus executable bits. A launcher some other tool or the user
    // wrote is deleted one at a time, from its own Fix button, never in bulk.
    QList<HealthIssue> all;
    for (const HealthIssue &i : std::as_const(m_issueList)) {
        if (i.kind == HealthIssue::NotExecutable || i.managed) {
            all << i;
        }
    }
    run(QStringLiteral("fix"), [mgr = m_manager, all] {
        OpResult r;
        r.ok = true;
        for (const HealthIssue &i : all) {
            const OpResult one = mgr.fix(i);
            r.ok = r.ok && one.ok;
        }
        r.message =
            r.ok ? QObject::tr("Fixed %1 problems").arg(all.size()) : QObject::tr("Some problems could not be fixed");
        return r;
    });
    connect(
        this, &AppImageController::operationFinished, this,
        [this](const QString &op, bool, const QString &, const QString &) {
            if (op == QLatin1String("fix")) {
                checkHealth();
            }
        },
        Qt::SingleShotConnection);
}

void AppImageController::checkUpdate(const QString &path)
{
    m_updater.check(path);
}

void AppImageController::update(const QString &path)
{
    const auto it = m_checks.constFind(path);
    if (it == m_checks.constEnd() || !it->available) {
        Q_EMIT operationFinished(QStringLiteral("update"), false, tr("Check for updates first"), path);
        return;
    }
    ++m_busy;
    Q_EMIT busyChanged();
    m_updater.update(path, *it);
}

void AppImageController::rollback(const QString &path)
{
    run(QStringLiteral("rollback"), [mgr = m_manager, path] { return mgr.rollback(path); });
}
} // namespace Wrangler

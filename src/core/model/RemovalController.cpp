// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/RemovalController.h"

#include "containers/ContainerEngine.h"
#include "containers/ContainerJobs.h"

#include "appimage/AppImageManager.h"
#include "backends/snap/SnapOps.h"
#include "graph/RemovalPlanner.h"
#include "jobs/KAuthJob.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QMap>
#include <QSet>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
// Keys of the container-image cleanup are "image:<engine>:<id>"; one removal command per engine.
QMap<QString, QStringList> imagesByEngine(const QStringList &keys)
{
    QMap<QString, QStringList> out;
    for (const QString &k : keys) {
        const QStringList parts = k.split(QLatin1Char(':'));
        if (parts.size() >= 3) {
            out[parts.at(1)] << parts.mid(2).join(QLatin1Char(':'));
        }
    }
    return out;
}
} // namespace

namespace
{
bool isPacman(Source s)
{
    return s == Source::Native || s == Source::Aur;
}

QVariantMap itemMap(const Item &i, bool target)
{
    return {{QStringLiteral("key"), ItemListModel::refKey(i.ref)},
            {QStringLiteral("name"), i.name},
            {QStringLiteral("version"), i.version},
            {QStringLiteral("source"), int(i.ref.source)},
            {QStringLiteral("sourceName"), sourceName(i.ref.source)},
            {QStringLiteral("size"), i.installedSize},
            {QStringLiteral("target"), target}};
}

QVariantMap section(const QString &id, const QString &title, const QString &description, const QVariantList &items,
                    const QString &empty)
{
    qint64 total = 0;
    for (const QVariant &v : items) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("selected")).toBool()) {
            total += m.value(QStringLiteral("size")).toLongLong();
        }
    }
    return {{QStringLiteral("id"), id},
            {QStringLiteral("title"), title},
            {QStringLiteral("description"), description},
            {QStringLiteral("items"), items},
            {QStringLiteral("totalSize"), total},
            {QStringLiteral("emptyText"), empty}};
}
} // namespace

RemovalController::RemovalController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                                     const AppImagePaths &appImagePaths, QObject *parent)
    : QObject(parent), m_inventory(inventory), m_queue(queue), m_exec(executors), m_appImagePaths(appImagePaths)
{
    // Whatever just changed, the lists on the Cleanup page are stale.
    connect(m_queue, &JobQueue::jobFinished, this, [this] { scan(); });
    connect(m_inventory, &ItemListModel::graphChanged, this, [this] { scan(); });
}

bool RemovalController::helperInstalled() const
{
    return m_exec.mode() != Executors::Real || KAuthJob::helperInstalled();
}

QVariantMap RemovalController::previewFor(const QList<int> &targets, bool withDeps, bool alsoConfig) const
{
    QVariantMap out{{QStringLiteral("ok"), false}, {QStringLiteral("dryRun"), dryRun()}};
    const auto graph = m_inventory->graph();
    if (!graph || targets.isEmpty()) {
        out[QStringLiteral("message")] = tr("Nothing selected");
        return out;
    }
    QList<int> supported;
    QStringList warnings;
    for (int t : targets) {
        if (graph->item(t).ref.source == Source::AppImage) {
            warnings << tr("%1 is an AppImage; remove it from the AppImages page.").arg(graph->item(t).name);
        } else if (graph->item(t).ref.source == Source::Game) {
            warnings << tr("%1 is managed by %2; use its Modify button to open it there.")
                            .arg(graph->item(t).name, graph->item(t).origin);
        } else if (graph->item(t).ref.source == Source::Unmanaged) {
            warnings << tr("%1 was installed by hand; use the Remove button on its own page.").arg(graph->item(t).name);
        } else if (graph->item(t).ref.source == Source::Container) {
            warnings << tr("%1 is held by %2; use the Remove button on its own page.")
                            .arg(graph->item(t).name, graph->item(t).origin);
        } else {
            supported << t;
        }
    }
    const RemovalPreview plan = planRemoval(*graph, supported, withDeps, alsoConfig);

    QVariantList items;
    QSet<int> targetSet(supported.begin(), supported.end());
    QStringList pacmanNames;
    QList<FlatpakRefId> flatpaks;
    QStringList commands;
    QList<std::pair<bool, QString>> snaps; // app?, name
    for (int n : plan.toRemove) {
        const Item &it = graph->item(n);
        items.append(itemMap(it, targetSet.contains(n)));
        if (isPacman(it.ref.source)) {
            pacmanNames << it.ref.id;
        } else if (it.ref.source == Source::Flatpak) {
            flatpaks << FlatpakRefId::fromItemId(it.ref.id);
        } else if (it.ref.source == Source::Snap) {
            snaps.append({it.kind == Kind::Application, it.ref.id});
        }
    }
    if (!pacmanNames.isEmpty()) {
        commands << Executors::commandsForPackages(pacmanNames, alsoConfig);
    }
    commands << FlatpakOps::commandLines(flatpaks);
    for (const auto &s : snaps) {
        commands << SnapOps::commandLines(s.second, {}, false);
    }

    QVariantList blockers;
    for (qsizetype i = 0; i < plan.blockedBy.size(); ++i) {
        blockers.append(QVariantMap{{QStringLiteral("name"), graph->item(plan.blockedBy.at(i)).name},
                                    {QStringLiteral("needs"), graph->item(plan.blockedNeeds.at(i)).name}});
    }
    QStringList kept;
    for (int k : plan.keptShared) {
        if (kept.size() < 12) {
            kept << graph->item(k).name;
        }
    }
    QStringList bySource;
    QHash<int, int> counts;
    for (int n : plan.toRemove) {
        ++counts[int(graph->item(n).ref.source)];
    }
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        bySource << QStringLiteral("%1 %2").arg(it.value()).arg(sourceName(static_cast<Source>(it.key())));
    }
    const bool needsHelper = !pacmanNames.isEmpty() && !helperInstalled();
    if (needsHelper) {
        warnings << tr("The Wrangler helper is not installed, so package changes cannot be made from here.");
    }
    out[QStringLiteral("ok")] = !plan.toRemove.isEmpty() && !plan.blocked();
    out[QStringLiteral("blocked")] = plan.blocked();
    out[QStringLiteral("blockers")] = blockers;
    out[QStringLiteral("items")] = items;
    out[QStringLiteral("count")] = int(plan.toRemove.size());
    out[QStringLiteral("freedSize")] = plan.freedSize;
    out[QStringLiteral("keptNames")] = kept;
    out[QStringLiteral("keptCount")] = int(plan.keptShared.size());
    out[QStringLiteral("commands")] = commands;
    out[QStringLiteral("bySource")] = bySource.join(QStringLiteral(", "));
    out[QStringLiteral("needsHelper")] = needsHelper;
    out[QStringLiteral("warnings")] = warnings;
    out[QStringLiteral("graphKeys")] = [&] {
        QStringList keys;
        for (int n : plan.toRemove) {
            keys << ItemListModel::refKey(graph->item(n).ref);
        }
        return keys;
    }();
    return out;
}

QVariantMap RemovalController::switchPreview(const QString &refKey) const
{
    const auto graph = m_inventory->graph();
    const int n = graph ? graph->indexOf(m_inventory->itemRef(refKey)) : -1;
    if (n < 0 || graph->item(n).ref.source != Source::AppImage) {
        return preview({refKey}, true, false);
    }
    // An AppImage: the file and what Wrangler made for it.
    const Item &it = graph->item(n);
    const AppImageManager mgr(m_appImagePaths);
    const RemovalPlan plan = mgr.planRemoval(it.path.isEmpty() ? it.ref.id : it.path);
    QVariantList items;
    qint64 size = 0;
    for (const QString &f : plan.files) {
        const QFileInfo fi(f);
        size += fi.size();
        items.append(QVariantMap{{QStringLiteral("name"), f}, {QStringLiteral("size"), fi.size()}});
    }
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("dryRun"), dryRun()},
            {QStringLiteral("items"), items},
            {QStringLiteral("count"), int(items.size())},
            {QStringLiteral("freedSize"), size},
            {QStringLiteral("commands"), QStringList{QStringLiteral("rm -- %1").arg(plan.path)}}};
}

QVariantMap RemovalController::preview(const QStringList &refKeys, bool withDeps, bool alsoConfig) const
{
    const auto graph = m_inventory->graph();
    QList<int> targets;
    if (graph) {
        for (const QString &k : refKeys) {
            const int n = graph->indexOf(m_inventory->itemRef(k));
            if (n >= 0) {
                targets << n;
            }
        }
    }
    return previewFor(targets, withDeps, alsoConfig);
}

int RemovalController::queueRemoval(const QList<int> &targets, bool withDeps, bool alsoConfig, const QString &title)
{
    const QList<JobSpec> specs = specsFor(targets, withDeps, alsoConfig, title, nullptr);
    for (const JobSpec &s : specs) {
        m_queue->enqueue(s.title, s.source, s.factory, s.commands);
    }
    return int(specs.size());
}

QList<JobSpec> RemovalController::removalSpecs(const QStringList &refKeys, bool withDeps, bool alsoConfig,
                                               QString *problem) const
{
    const auto graph = m_inventory->graph();
    QList<int> targets;
    QString title = tr("Remove");
    if (graph) {
        for (const QString &k : refKeys) {
            const int n = graph->indexOf(m_inventory->itemRef(k));
            if (n >= 0) {
                targets << n;
            }
        }
        if (targets.size() == 1) {
            title = graph->item(targets.first()).name;
        }
    }
    return specsFor(targets, withDeps, alsoConfig, title, problem, true);
}

QList<JobSpec> RemovalController::specsFor(const QList<int> &targets, bool withDeps, bool alsoConfig,
                                           const QString &title, QString *problem, bool appImages) const
{
    auto fail = [problem](const QString &why) {
        if (problem) {
            *problem = why;
        }
        return QList<JobSpec>{};
    };
    const auto graph = m_inventory->graph();
    if (!graph) {
        return fail(tr("The list of installed software is not loaded yet."));
    }
    QList<int> supported;
    QStringList appImagePaths;
    for (int t : targets) {
        const Item &it = graph->item(t);
        const Source src = it.ref.source;
        if (src == Source::AppImage && appImages) {
            appImagePaths << (it.path.isEmpty() ? it.ref.id : it.path);
        } else if (src != Source::AppImage && src != Source::Game && src != Source::Container &&
                   src != Source::Unmanaged) {
            supported << t;
        }
    }
    QList<JobSpec> out;
    // An AppImage is a file of the user's: it goes the way the AppImages page removes one (the image, its launchers
    // and icons, to the trash when that is the setting), never the folders that only look related.
    const AppImagePaths ap = m_appImagePaths;
    const bool dry = dryRun();
    for (const QString &path : std::as_const(appImagePaths)) {
        if (!QFileInfo::exists(path)) {
            return fail(tr("The AppImage %1 is no longer there.").arg(path));
        }
        out.append({tr("%1: remove the AppImage").arg(title),
                    Source::AppImage,
                    [ap, path, dry]() -> Job * {
                        const AppImageManager mgr(ap);
                        const RemovalPlan plan = mgr.planRemoval(path);
                        if (dry) {
                            QStringList cmds;
                            for (const QString &f : plan.files) {
                                cmds << QStringLiteral("rm -- %1").arg(f);
                            }
                            return new DryRunJob(cmds);
                        }
                        return new FunctionJob([ap, plan](Job &job) {
                            const AppImageManager mgr(ap);
                            const OpResult r = mgr.remove(plan, {});
                            for (const QString &f : plan.files) {
                                job.log(QObject::tr("removed %1").arg(f));
                            }
                            return JobOutcome{r.ok, r.ok ? QObject::tr("Removed") : r.message};
                        });
                    },
                    {QStringLiteral("rm -- %1").arg(path)}});
    }
    if (supported.isEmpty()) {
        if (!out.isEmpty()) {
            return out;
        }
        return fail(tr("It is no longer installed, or Wrangler cannot remove this kind of item."));
    }
    // Recomputed here, from the current graph: what the user confirmed is a request, not a plan.
    const RemovalPreview plan = planRemoval(*graph, supported, withDeps, alsoConfig);
    if (plan.toRemove.isEmpty()) {
        return fail(tr("It is no longer installed, or Wrangler cannot remove this kind of item."));
    }
    if (plan.blocked()) {
        return fail(tr("%1 still needs it, so it cannot be removed.").arg(graph->item(plan.blockedBy.first()).name));
    }
    QStringList pacmanNames;
    QList<FlatpakRefId> flatpaks;
    QList<SnapRemoval> apps, bases;
    for (int n : plan.toRemove) {
        const Item &it = graph->item(n);
        if (isPacman(it.ref.source)) {
            pacmanNames << it.ref.id;
        } else if (it.ref.source == Source::Flatpak) {
            flatpaks << FlatpakRefId::fromItemId(it.ref.id);
        } else if (it.ref.source == Source::Snap) {
            (it.kind == Kind::Application ? apps : bases).append({it.ref.id, {}});
        }
    }
    const Executors ex = m_exec;
    if (!pacmanNames.isEmpty()) {
        out.append({tr("%1: remove %2").arg(title, tr("%n package(s)", nullptr, int(pacmanNames.size()))),
                    Source::Native,
                    [ex, pacmanNames, alsoConfig] { return ex.removePackages(pacmanNames, alsoConfig); },
                    Executors::commandsForPackages(pacmanNames, alsoConfig)});
    }
    if (!flatpaks.isEmpty()) {
        out.append({tr("%1: uninstall %2").arg(title, tr("%n Flatpak item(s)", nullptr, int(flatpaks.size()))),
                    Source::Flatpak, [ex, flatpaks] { return ex.removeFlatpaks(flatpaks); },
                    FlatpakOps::commandLines(flatpaks)});
    }
    if (!apps.isEmpty() || !bases.isEmpty()) {
        const QList<SnapRemoval> snaps = apps + bases; // apps first, then the bases they ran on
        QStringList cmds;
        for (const SnapRemoval &s : snaps) {
            cmds << SnapOps::commandLines(s.name, s.revision, false);
        }
        out.append({tr("%1: remove %2").arg(title, tr("%n snap(s)", nullptr, int(snaps.size()))), Source::Snap,
                    [ex, snaps] { return ex.removeSnaps(snaps); }, cmds});
    }
    return out;
}

int RemovalController::remove(const QStringList &refKeys, bool withDeps, bool alsoConfig)
{
    const auto graph = m_inventory->graph();
    QList<int> targets;
    QString title = tr("Remove");
    if (graph) {
        for (const QString &k : refKeys) {
            const int n = graph->indexOf(m_inventory->itemRef(k));
            if (n >= 0) {
                targets << n;
            }
        }
        if (targets.size() == 1) {
            title = graph->item(targets.first()).name;
        }
    }
    return queueRemoval(targets, withDeps, alsoConfig, title);
}

void RemovalController::scan()
{
    if (m_scanning || !m_inventory->graph()) {
        return;
    }
    m_scanning = true;
    Q_EMIT scanningChanged();

    struct Result {
        QVariantList sections;
        QHash<QString, SectionData> data;
    };
    auto *w = new QFutureWatcher<Result>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        Result r = w->result();
        w->deleteLater();
        m_sections = r.sections;
        m_data = r.data;
        m_scanning = false;
        Q_EMIT scanningChanged();
        Q_EMIT sectionsChanged();
    });
    const auto graph = m_inventory->graph();
    const AppImagePaths paths = m_appImagePaths;
    const QString snapSocket = QStringLiteral("/run/snapd.socket");
    const bool real = m_exec.mode() != Executors::Direct;
    const QList<ContainerEngine> engines = m_containerEngines;
    w->setFuture(QtConcurrent::run([graph, paths, snapSocket, real, engines] {
        Result res;
        auto add = [&](const QString &id, const QString &title, const QString &desc, const QVariantList &items,
                       const QString &empty, const QHash<QString, QVariantMap> &byKey, const QStringList &files = {}) {
            res.sections.append(section(id, title, desc, items, empty));
            res.data[id] = {byKey, files};
        };

        // 1. Packages nothing you chose needs. The heads are what `pacman -Qdtt` lists; those that are also
        //    optionally used by something (not listed by `pacman -Qdt`) start unticked.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            for (int n = 0; n < graph->nodeCount(); ++n) {
                const Item &it = graph->item(n);
                if (!isPacman(it.ref.source) || !graph->isOrphan(n) || !graph->hardIn(n).isEmpty()) {
                    continue;
                }
                QStringList optional;
                for (const auto &l : graph->dependents(n)) {
                    if (l.type == EdgeType::OptDepends) {
                        optional << graph->item(l.node).name;
                    }
                }
                QVariantMap m = itemMap(it, true);
                m[QStringLiteral("size")] = planRemoval(*graph, {n}, true, false).freedSize; // with what hangs below it
                m[QStringLiteral("detail")] =
                    optional.isEmpty()
                        ? tr("Nothing needs it")
                        : tr("Also an optional dependency of %1").arg(optional.mid(0, 4).join(QStringLiteral(", ")));
                m[QStringLiteral("selected")] = optional.isEmpty();
                items.append(m);
                by.insert(m.value(QStringLiteral("key")).toString(), m);
            }
            std::sort(items.begin(), items.end(), [](const QVariant &a, const QVariant &b) {
                return a.toMap().value(QStringLiteral("size")).toLongLong() >
                       b.toMap().value(QStringLiteral("size")).toLongLong();
            });
            add(QStringLiteral("orphans"), tr("Orphaned packages"),
                tr("Installed only as dependencies, and nothing you chose needs them any more. Removing one also "
                   "removes whatever only it kept alive. Ones still listed as optional by another package are "
                   "unticked."),
                items, tr("No orphaned packages."), by);
        }

        // 2. Flatpak runtimes and extensions nothing uses: libflatpak's own answer to `flatpak uninstall --unused`.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            for (const UnusedFlatpakRef &u : FlatpakOps::unusedRefs()) {
                QVariantMap m{{QStringLiteral("key"), QString(QStringLiteral("flatpak:") + u.ref.itemId())},
                              {QStringLiteral("name"), u.ref.name},
                              {QStringLiteral("version"), u.ref.branch},
                              {QStringLiteral("size"), u.installedSize},
                              {QStringLiteral("detail"),
                               u.ref.kind == QLatin1String("app") ? tr("Application") : tr("Runtime or extension")},
                              {QStringLiteral("selected"), true},
                              {QStringLiteral("sourceName"), sourceName(Source::Flatpak)},
                              {QStringLiteral("source"), int(Source::Flatpak)}};
                items.append(m);
                by.insert(m.value(QStringLiteral("key")).toString(), m);
            }
            add(QStringLiteral("flatpak-unused"), tr("Unused Flatpak runtimes"),
                tr("Runtimes and extensions that no installed Flatpak app needs, exactly what “flatpak uninstall "
                   "--unused” would remove."),
                items, tr("No unused Flatpak runtimes."), by);
        }

        // 3. Snap bases and content snaps that nothing needs.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            for (int n = 0; n < graph->nodeCount(); ++n) {
                const Item &it = graph->item(n);
                if (it.ref.source != Source::Snap || !graph->isOrphan(n) || it.kind != Kind::Runtime ||
                    it.ref.id == QLatin1String("snapd")) {
                    continue;
                }
                QVariantMap m = itemMap(it, true);
                m[QStringLiteral("key")] = QString(QStringLiteral("snap:") + it.ref.id);
                m[QStringLiteral("detail")] = tr("Base or content snap no installed snap uses");
                m[QStringLiteral("selected")] = true;
                items.append(m);
                by.insert(m.value(QStringLiteral("key")).toString(), m);
            }
            add(QStringLiteral("snap-unused"), tr("Unused snap bases"),
                tr("Bases and content snaps that no installed snap needs. snapd installs them again if an app asks for "
                   "one."),
                items, tr("No unused snap bases."), by);
        }

        // 4. Old snap revisions snapd keeps for rollback.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            if (real) {
                for (const SnapRevision &r : SnapOps::disabledRevisions(snapSocket)) {
                    QVariantMap m{
                        {QStringLiteral("key"), QString(QStringLiteral("snaprev:%1:%2").arg(r.name, r.revision))},
                        {QStringLiteral("name"), r.name},
                        {QStringLiteral("version"), r.version},
                        {QStringLiteral("size"), r.size},
                        {QStringLiteral("detail"), tr("Old revision %1").arg(r.revision)},
                        {QStringLiteral("selected"), true},
                        {QStringLiteral("sourceName"), sourceName(Source::Snap)},
                        {QStringLiteral("source"), int(Source::Snap)}};
                    items.append(m);
                    by.insert(m.value(QStringLiteral("key")).toString(), m);
                }
            }
            add(QStringLiteral("snap-revisions"), tr("Old snap revisions"),
                tr("snapd keeps the previous revision of each snap so it can roll back. Removing them frees space; the "
                   "current revision is untouched."),
                items, tr("No old snap revisions."), by);
        }

        // 5. Old downloaded packages. The newest three versions and the installed one always stay.
        {
            const Alpm::Context live;
            const QList<Alpm::CacheFile> files = Alpm::cacheCleanPlan(live, 3, false);
            qint64 total = 0;
            QStringList paths2;
            for (const Alpm::CacheFile &f : files) {
                total += f.size;
                paths2 << f.path;
            }
            QVariantList items;
            QHash<QString, QVariantMap> by;
            if (!files.isEmpty()) {
                QVariantMap m{
                    {QStringLiteral("key"), QStringLiteral("cache")},
                    {QStringLiteral("name"), tr("Old package versions in the pacman cache")},
                    {QStringLiteral("version"), QString()},
                    {QStringLiteral("size"), total},
                    {QStringLiteral("detail"),
                     tr("%n file(s); the three newest versions of each package and the installed version are kept",
                        nullptr, int(files.size()))},
                    {QStringLiteral("selected"), true},
                    {QStringLiteral("sourceName"), sourceName(Source::Native)},
                    {QStringLiteral("source"), int(Source::Native)}};
                items.append(m);
                by.insert(QStringLiteral("cache"), m);
            }
            add(QStringLiteral("pacman-cache"), tr("Package cache"),
                tr("Packages pacman downloaded earlier and no longer needs. Deleting them cannot break the system; "
                   "reinstalling an old version would download it again."),
                items, tr("The package cache is already tidy."), by, paths2);
        }

        // 6. Launchers that point at AppImages that no longer exist.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            const AppImageManager mgr(paths);
            for (const HealthIssue &i : mgr.healthCheck()) {
                if (i.kind != HealthIssue::BrokenLauncher) {
                    continue;
                }
                QVariantMap m{
                    {QStringLiteral("key"), QString(QStringLiteral("launcher:") + i.path)},
                    {QStringLiteral("name"), QFileInfo(i.path).fileName()},
                    {QStringLiteral("version"), QString()},
                    {QStringLiteral("size"), qint64(QFileInfo(i.path).size())},
                    {QStringLiteral("detail"), i.message},
                    {QStringLiteral("selected"), i.managed}, // other tools' launchers are listed but start unticked
                    {QStringLiteral("sourceName"), sourceName(Source::AppImage)},
                    {QStringLiteral("source"), int(Source::AppImage)}};
                items.append(m);
                by.insert(m.value(QStringLiteral("key")).toString(), m);
            }
            add(QStringLiteral("launchers"), tr("Broken launchers"),
                tr("Menu, desktop and autostart entries that point at an AppImage which is gone."), items,
                tr("No broken launchers."), by);
        }

        // 7. Container images with no name that no container uses: usually left over from rebuilding an image.
        {
            QVariantList items;
            QHash<QString, QVariantMap> by;
            for (const ContainerEngine &engine : engines) {
                if (!engine.available()) {
                    continue;
                }
                for (const ContainerObject &o : engine.scanImages()) {
                    if (!o.dangling || o.usedBy > 0) {
                        continue;
                    }
                    QVariantMap m{{QStringLiteral("key"), QStringLiteral("image:%1:%2").arg(engine.program(), o.id)},
                                  {QStringLiteral("name"), tr("Untagged image %1").arg(o.id.left(12))},
                                  {QStringLiteral("version"), QString()},
                                  {QStringLiteral("size"), o.size},
                                  {QStringLiteral("detail"),
                                   tr("%1 image with no name, not used by any container").arg(engine.displayName())},
                                  {QStringLiteral("selected"), true},
                                  {QStringLiteral("sourceName"), sourceName(Source::Container)},
                                  {QStringLiteral("source"), int(Source::Container)}};
                    items.append(m);
                    by.insert(m.value(QStringLiteral("key")).toString(), m);
                }
            }
            add(QStringLiteral("container-images"), tr("Unused container images"),
                tr("Images with no name that no container uses, usually left behind when an image is rebuilt. "
                   "Removing them frees the space, and a rebuild recreates anything you still need."),
                items, tr("No unused container images."), by);
        }
        return res;
    }));
}

QVariantMap RemovalController::previewSection(const QString &id, const QStringList &selectedKeys) const
{
    const SectionData data = m_data.value(id);
    QStringList keys;
    for (const QString &k : selectedKeys) {
        if (data.items.contains(k)) {
            keys << k;
        }
    }
    if (id == QLatin1String("orphans")) {
        return preview(keys, true, false);
    }
    QVariantMap out{{QStringLiteral("dryRun"), dryRun()},
                    {QStringLiteral("blocked"), false},
                    {QStringLiteral("blockers"), QVariantList()},
                    {QStringLiteral("keptNames"), QStringList()},
                    {QStringLiteral("keptCount"), 0}};
    QVariantList items;
    qint64 size = 0;
    QStringList commands, warnings;
    QList<FlatpakRefId> flatpaks;
    for (const QString &k : keys) {
        const QVariantMap m = data.items.value(k);
        items.append(m);
        size += m.value(QStringLiteral("size")).toLongLong();
        if (id == QLatin1String("flatpak-unused")) {
            flatpaks << FlatpakRefId::fromItemId(k.mid(8));
        } else if (id == QLatin1String("snap-unused")) {
            commands << SnapOps::commandLines(k.mid(5), {}, false);
        } else if (id == QLatin1String("snap-revisions")) {
            const QStringList p = k.split(QLatin1Char(':'));
            commands << SnapOps::commandLines(p.value(1), p.value(2), false);
        }
    }
    if (id == QLatin1String("flatpak-unused")) {
        commands << FlatpakOps::commandLines(flatpaks);
    } else if (id == QLatin1String("pacman-cache") && !keys.isEmpty()) {
        commands << tr("delete %n old package file(s) from /var/cache/pacman/pkg", nullptr,
                       int(data.cacheFiles.size()));
        if (!helperInstalled()) {
            warnings << tr("The Wrangler helper is not installed, so package changes cannot be made from here.");
        }
    } else if (id == QLatin1String("launchers")) {
        for (const QString &k : keys) {
            commands << QStringLiteral("rm -- %1").arg(k.mid(9));
        }
    } else if (id == QLatin1String("container-images") && !keys.isEmpty()) {
        const QMap<QString, QStringList> byEngine = imagesByEngine(keys);
        for (auto it = byEngine.cbegin(); it != byEngine.cend(); ++it) {
            commands << containerEngine(it.key()).removeCommandLine(ContainerObject::Image, it.value());
        }
    }
    out[QStringLiteral("ok")] = !items.isEmpty();
    out[QStringLiteral("items")] = items;
    out[QStringLiteral("count")] = int(items.size());
    out[QStringLiteral("freedSize")] = size;
    out[QStringLiteral("commands")] = commands;
    out[QStringLiteral("warnings")] = warnings;
    out[QStringLiteral("needsHelper")] = false;
    out[QStringLiteral("bySource")] = QString();
    out[QStringLiteral("graphKeys")] = QStringList();
    return out;
}

int RemovalController::cleanSection(const QString &id, const QStringList &selectedKeys)
{
    const SectionData data = m_data.value(id);
    QStringList keys;
    for (const QString &k : selectedKeys) {
        if (data.items.contains(k)) { // only what the last scan offered
            keys << k;
        }
    }
    if (keys.isEmpty()) {
        return 0;
    }
    const Executors ex = m_exec;
    if (id == QLatin1String("orphans")) {
        return remove(keys, true, false);
    }
    if (id == QLatin1String("flatpak-unused")) {
        QList<FlatpakRefId> refs;
        for (const QString &k : keys) {
            refs << FlatpakRefId::fromItemId(k.mid(8));
        }
        m_queue->enqueue(
            tr("Remove %n unused Flatpak runtime(s)", nullptr, int(refs.size())), Source::Flatpak,
            [ex, refs] { return ex.removeFlatpaks(refs); }, FlatpakOps::commandLines(refs));
        return 1;
    }
    if (id == QLatin1String("snap-unused") || id == QLatin1String("snap-revisions")) {
        QList<SnapRemoval> snaps;
        QStringList cmds;
        for (const QString &k : keys) {
            SnapRemoval s;
            if (id == QLatin1String("snap-unused")) {
                s.name = k.mid(5);
            } else {
                const QStringList p = k.split(QLatin1Char(':'));
                s = {p.value(1), p.value(2)};
            }
            snaps << s;
            cmds << SnapOps::commandLines(s.name, s.revision, false);
        }
        m_queue->enqueue(
            id == QLatin1String("snap-unused") ? tr("Remove %n unused snap base(s)", nullptr, int(snaps.size()))
                                               : tr("Remove %n old snap revision(s)", nullptr, int(snaps.size())),
            Source::Snap, [ex, snaps] { return ex.removeSnaps(snaps); }, cmds);
        return 1;
    }
    if (id == QLatin1String("pacman-cache")) {
        const QStringList files = data.cacheFiles;
        m_queue->enqueue(tr("Clean the package cache (%n file(s))", nullptr, int(files.size())), Source::Native,
                         [ex, files] { return ex.cleanPacmanCache(files); },
                         {tr("delete %n old package file(s)", nullptr, int(files.size()))});
        return 1;
    }
    if (id == QLatin1String("container-images")) {
        const bool dry = dryRun();
        const QMap<QString, QStringList> byEngine = imagesByEngine(keys);
        for (auto it = byEngine.cbegin(); it != byEngine.cend(); ++it) {
            const ContainerEngine engine = containerEngine(it.key());
            const QStringList ids = it.value();
            m_queue->enqueue(
                tr("Remove %n unused %1 image(s)", nullptr, int(ids.size())).arg(engine.displayName()),
                Source::Container,
                [engine, ids, dry] { return makeContainerRemovalJob(engine, ContainerObject::Image, ids, dry); },
                {engine.removeCommandLine(ContainerObject::Image, ids)});
        }
        return 1;
    }
    if (id == QLatin1String("launchers")) {
        QStringList paths;
        for (const QString &k : keys) {
            paths << k.mid(9);
        }
        const AppImagePaths ap = m_appImagePaths;
        const bool dry = dryRun();
        m_queue->enqueue(
            tr("Remove %n broken launcher(s)", nullptr, int(paths.size())), Source::AppImage, [ap, paths, dry] {
                if (dry) {
                    QStringList cmds;
                    for (const QString &p : paths) {
                        cmds << QStringLiteral("rm -- %1").arg(p);
                    }
                    return static_cast<Job *>(new DryRunJob(cmds));
                }
                return static_cast<Job *>(new FunctionJob([ap, paths](Job &job) {
                    const AppImageManager mgr(ap);
                    int fixed = 0;
                    for (const HealthIssue &i : mgr.healthCheck()) { // only launchers that are still broken right now
                        if (i.kind == HealthIssue::BrokenLauncher && paths.contains(i.path) && mgr.fix(i).ok) {
                            job.log(QObject::tr("removed %1").arg(i.path));
                            ++fixed;
                        }
                    }
                    return JobOutcome{true, QObject::tr("Removed %n launcher(s)", nullptr, fixed)};
                }));
            });
        return 1;
    }
    return 0;
}
ContainerEngine RemovalController::containerEngine(const QString &program) const
{
    for (const ContainerEngine &e : m_containerEngines) {
        if (e.program() == program) {
            return e;
        }
    }
    return ContainerEngine(program);
}
} // namespace Wrangler

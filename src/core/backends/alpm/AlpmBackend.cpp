// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/alpm/AlpmBackend.h"

#include "categorise/DesktopFile.h"
#include "model/IconSource.h"

#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QFuture>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QtConcurrent>

#include <alpm.h>

namespace Wrangler
{
namespace
{
QStringList syncRepoNames(const QString &root)
{
    QStringList repos;
    QFile conf(QDir(root).filePath(QStringLiteral("etc/pacman.conf")));
    if (!conf.open(QIODevice::ReadOnly)) {
        return repos;
    }
    while (!conf.atEnd()) {
        const QByteArray line = conf.readLine().trimmed();
        if (line.size() > 2 && line.startsWith('[') && line.endsWith(']')) {
            const QString name = QString::fromUtf8(line.mid(1, line.size() - 2));
            if (name != QLatin1String("options")) {
                repos << name;
            }
        }
    }
    return repos;
}

struct Handle {
    alpm_handle_t *h = nullptr;
    explicit Handle(const QString &root, const QString &db)
    {
        alpm_errno_t err = ALPM_ERR_OK;
        h = alpm_initialize(root.toUtf8().constData(), db.toUtf8().constData(), &err);
        if (!h) {
            qWarning("alpm_initialize failed: %s", alpm_strerror(err));
        }
    }
    ~Handle()
    {
        if (h) {
            alpm_release(h);
        }
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
};

QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}
} // namespace

AlpmBackend::AlpmBackend(const QString &root, const QString &dbPath, const QString &logPath, QObject *parent)
    : Backend(parent), m_root(root), m_dbPath(dbPath)
{
    if (!logPath.isEmpty() && QFile::exists(logPath)) {
        m_debounce = new QTimer(this);
        m_debounce->setSingleShot(true);
        m_debounce->setInterval(1500);
        connect(m_debounce, &QTimer::timeout, this, &Backend::changed);
        m_watcher = new QFileSystemWatcher({logPath}, this);
        connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this, logPath] {
            // Rotated logs drop out of the watch list; re-add.
            if (!m_watcher->files().contains(logPath) && QFile::exists(logPath)) {
                m_watcher->addPath(logPath);
            }
            m_debounce->start();
        });
    }
}

Inventory AlpmBackend::readInventory() const
{
    Inventory inv;
    Handle handle(m_root, m_dbPath);
    if (!handle.h) {
        return inv;
    }
    alpm_handle_t *h = handle.h;
    alpm_db_t *local = alpm_get_localdb(h);

    // Which repo a package name lives in; foreign = in none.
    QHash<QString, QString> repoOf;
    const QStringList repos = syncRepoNames(m_root);
    for (const QString &repo : repos) {
        alpm_db_t *db = alpm_register_syncdb(h, repo.toUtf8().constData(), ALPM_SIG_USE_DEFAULT);
        if (!db) {
            continue;
        }
        for (alpm_list_t *i = alpm_db_get_pkgcache(db); i; i = i->next) {
            repoOf.insert(str(alpm_pkg_get_name(static_cast<alpm_pkg_t *>(i->data))), repo);
        }
    }
    const bool haveRepos = !repoOf.isEmpty();

    // Provider resolution: a dependency can be met by a package of that name or by anything that provides it
    // (with a version: "libfoo.so=0-32" must not resolve to the 64-bit "libfoo.so=0-64"). Real names come first.
    QHash<QString, QList<alpm_pkg_t *>> providers;
    for (alpm_list_t *i = alpm_db_get_pkgcache(local); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        providers[str(alpm_pkg_get_name(pkg))].prepend(pkg);
    }
    for (alpm_list_t *i = alpm_db_get_pkgcache(local); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        for (alpm_list_t *p = alpm_pkg_get_provides(pkg); p; p = p->next) {
            QList<alpm_pkg_t *> &list = providers[str(static_cast<alpm_depend_t *>(p->data)->name)];
            if (!list.contains(pkg)) {
                list.append(pkg);
            }
        }
    }
    // Every installed package that satisfies a dependency. pacman's own "Required By" (and so -Qdt and -Rs) counts a
    // package as needed if it could satisfy the dependency, even when another provider would do too.
    auto satisfiers = [&](alpm_depend_t *dep) -> QStringList {
        const QList<alpm_pkg_t *> cands = providers.value(str(dep->name));
        QStringList out;
        if (cands.isEmpty()) {
            return out;
        }
        if (cands.size() == 1) {
            return {str(alpm_pkg_get_name(cands.first()))};
        }
        char *depString = alpm_dep_compute_string(dep);
        for (alpm_pkg_t *c : cands) {
            alpm_list_t *one = alpm_list_add(nullptr, c);
            if (alpm_find_satisfier(one, depString)) {
                out << str(alpm_pkg_get_name(c));
            }
            alpm_list_free(one);
        }
        free(depString);
        if (out.isEmpty()) {
            out << str(alpm_pkg_get_name(cands.first()));
        }
        return out;
    };

    for (alpm_list_t *i = alpm_db_get_pkgcache(local); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        Item item;
        const QString name = str(alpm_pkg_get_name(pkg));
        item.foreign = haveRepos && !repoOf.contains(name);
        item.ref = {item.foreign ? Source::Aur : Source::Native, name};
        item.name = name;
        item.version = str(alpm_pkg_get_version(pkg));
        item.summary = str(alpm_pkg_get_desc(pkg));
        item.installedSize = alpm_pkg_get_isize(pkg);
        item.explicitlyInstalled = alpm_pkg_get_reason(pkg) == ALPM_PKG_REASON_EXPLICIT;
        item.origin = item.foreign ? QStringLiteral("foreign") : repoOf.value(name);
        for (alpm_list_t *g = alpm_pkg_get_groups(pkg); g; g = g->next) {
            item.groups << str(static_cast<const char *>(g->data));
        }

        // Owned files: desktop entries and layout hints for the categoriser.
        alpm_filelist_t *fl = alpm_pkg_get_files(pkg);
        QSet<QString> hints;
        for (size_t f = 0; fl && f < fl->count; ++f) {
            const QString rel = str(fl->files[f].name);
            if (rel.startsWith(QLatin1String("usr/bin/")) || rel.startsWith(QLatin1String("usr/sbin/"))) {
                hints.insert(QStringLiteral("bin"));
            } else if (rel.startsWith(QLatin1String("usr/share/fonts/"))) {
                hints.insert(QStringLiteral("fonts"));
            } else if (rel.startsWith(QLatin1String("usr/lib/modules/"))) {
                hints.insert(QStringLiteral("modules"));
            } else if (rel.startsWith(QLatin1String("usr/include/"))) {
                hints.insert(QStringLiteral("headers"));
            } else if (rel.startsWith(QLatin1String("usr/lib/")) && rel.contains(QLatin1String(".so"))) {
                hints.insert(QStringLiteral("lib"));
            } else if (rel.startsWith(QLatin1String("usr/share/applications/")) &&
                       rel.endsWith(QLatin1String(".desktop"))) {
                const DesktopInfo d = parseDesktopFile(QDir(m_root).filePath(rel));
                if (d.valid && !d.noDisplay) {
                    if (item.icon.isEmpty()) {
                        item.icon = IconSource::fromDesktopValue(d.icon);
                    }
                    item.hasDesktopEntry = true;
                    item.terminalApp = item.terminalApp || d.terminal;
                    item.desktopCategories << d.categories;
                }
            }
        }
        item.pathHints = QStringList(hints.begin(), hints.end());
        inv.items.append(item);

        // Edges: hard deps always, optdeps only when installed.
        QSet<QString> seen;
        auto addEdges = [&](alpm_list_t *deps, EdgeType type) {
            for (alpm_list_t *d = deps; d; d = d->next) {
                auto *dep = static_cast<alpm_depend_t *>(d->data);
                const QString depName = str(dep->name);
                const QStringList targets = satisfiers(dep);
                for (const QString &target : targets) {
                    if (target == name) {
                        continue;
                    }
                    const QString dedupe = target + QLatin1Char(type == EdgeType::Depends ? 'd' : 'o');
                    if (seen.contains(dedupe)) {
                        continue;
                    }
                    seen.insert(dedupe);
                    Edge e;
                    e.from = {Source::Native, name};
                    e.to = {Source::Native, target};
                    e.type = type;
                    // The label names the dependency when it is virtual or has several providers; the planner
                    // uses it to tell "another provider remains" from "this was the only one".
                    if (depName != target || targets.size() > 1) {
                        e.label = depName;
                    }
                    inv.edges.append(e);
                }
            }
        };
        addEdges(alpm_pkg_get_depends(pkg), EdgeType::Depends);
        addEdges(alpm_pkg_get_optdepends(pkg), EdgeType::OptDepends);
    }

    // Edges were created before we knew which side is foreign; fix up sources.
    QHash<QString, Source> sourceOf;
    for (const Item &it : std::as_const(inv.items)) {
        sourceOf.insert(it.ref.id, it.ref.source);
    }
    for (Edge &e : inv.edges) {
        e.from.source = sourceOf.value(e.from.id, Source::Native);
        e.to.source = sourceOf.value(e.to.id, Source::Native);
    }
    return inv;
}

QFuture<Inventory> AlpmBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> AlpmBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> AlpmBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> AlpmBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> AlpmBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *AlpmBackend::execute(const InstallPlan &)
{
    return nullptr; // Read-only until phase 4.
}

QStringList AlpmBackend::files(const Item &item) const
{
    QStringList out;
    Handle handle(m_root, m_dbPath);
    if (!handle.h) {
        return out;
    }
    alpm_pkg_t *pkg = alpm_db_get_pkg(alpm_get_localdb(handle.h), item.ref.id.toUtf8().constData());
    if (!pkg) {
        return out;
    }
    alpm_filelist_t *fl = alpm_pkg_get_files(pkg);
    for (size_t f = 0; fl && f < fl->count; ++f) {
        out << QLatin1Char('/') + str(fl->files[f].name);
    }
    return out;
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/unmanaged/UnmanagedBackend.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QtConcurrent>

namespace Wrangler
{
UnmanagedBackend::UnmanagedBackend(const UnmanagedRoots &roots, QObject *parent) : Backend(parent), m_roots(roots) {}

Inventory UnmanagedBackend::readInventory() const
{
    Inventory inv;
    for (const UnmanagedEntry &e : scanUnmanaged(m_roots)) {
        Item it;
        it.ref = {Source::Unmanaged, e.path};
        it.name = e.name;
        it.installedSize = e.size;
        it.kind = e.isDir ? Kind::Application : e.kind == UnmanagedEntry::Tool ? Kind::CliTool : Kind::Data;
        it.explicitlyInstalled = true; // somebody put it there on purpose; nothing else can say it is no longer wanted
        it.origin = e.place;
        it.path = e.path;
        it.category = QObject::tr("Unmanaged software");
        const QString when =
            e.modified > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(e.modified).date(), QLocale::ShortFormat)
                           : QString();
        QStringList s{QObject::tr("Installed by hand in %1").arg(e.place),
                      QObject::tr("no package manager tracks it, so it never updates")};
        if (e.empty) {
            s << QObject::tr("an empty folder, probably a leftover");
        }
        if (!e.uninstaller.isEmpty()) {
            s << QObject::tr("has its own uninstaller");
        }
        if (!e.launchers.isEmpty()) {
            QStringList names;
            for (const QString &l : e.launchers) {
                names << QFileInfo(l).fileName();
            }
            s << QObject::tr("started by %1").arg(names.join(QStringLiteral(", ")));
        }
        if (!when.isEmpty()) {
            s << QObject::tr("changed %1").arg(when);
        }
        it.summary = s.join(QStringLiteral(" · "));
        inv.items.append(it);
    }
    return inv;
}

QFuture<Inventory> UnmanagedBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> UnmanagedBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> UnmanagedBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> UnmanagedBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> UnmanagedBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *UnmanagedBackend::execute(const InstallPlan &)
{
    return nullptr; // removal goes through UnmanagedController, with its own confirmation
}

QStringList UnmanagedBackend::files(const Item &item) const
{
    return {item.path};
}
} // namespace Wrangler

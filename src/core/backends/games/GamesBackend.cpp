// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/games/GamesBackend.h"

#include "model/IconSource.h"

#include <QtConcurrent>

namespace Wrangler
{
GamesBackend::GamesBackend(const GamePaths &paths, QObject *parent) : Backend(parent), m_paths(paths) {}

QString GamesBackend::launcherName(const QString &launcher)
{
    if (launcher == QLatin1String("steam")) {
        return QStringLiteral("Steam");
    }
    if (launcher == QLatin1String("lutris")) {
        return QStringLiteral("Lutris");
    }
    if (launcher == QLatin1String("heroic")) {
        return QStringLiteral("Heroic");
    }
    return launcher;
}

QString GamesBackend::itemId(const GameEntry &e)
{
    return e.launcher + (e.flatpak ? QStringLiteral("@flatpak:") : QStringLiteral(":")) + e.id;
}

GamesBackend::Parsed GamesBackend::parseItemId(const QString &itemId)
{
    Parsed p;
    const int colon = itemId.indexOf(QLatin1Char(':'));
    QString head = colon < 0 ? itemId : itemId.left(colon);
    p.id = colon < 0 ? QString() : itemId.mid(colon + 1);
    p.flatpak = head.endsWith(QLatin1String("@flatpak"));
    if (p.flatpak) {
        head.chop(8);
    }
    p.launcher = head;
    return p;
}

Inventory GamesBackend::readInventory() const
{
    QList<GameEntry> entries = scanGames(m_paths);
    measureSizes(entries); // reads file sizes; this runs off the main thread, like every backend's load
    Inventory inv;
    for (const GameEntry &e : entries) {
        Item it;
        it.ref = {Source::Game, itemId(e)};
        it.name = e.title;
        it.summary = e.detail;
        if (e.inside > 0) {
            // A store with games inside it: say why its size is small next to the folder it sits in.
            it.summary += QObject::tr(" · %n game(s) installed inside it are listed separately", nullptr, e.inside);
        }
        it.installedSize = e.size > 0 ? e.size : 0;
        it.kind = e.runtime ? Kind::Runtime : Kind::Application;
        it.explicitlyInstalled = !e.runtime; // the games are what you chose; runtimes sit behind them
        it.origin = launcherName(e.launcher) + (e.flatpak ? QStringLiteral(" (Flatpak)") : QString());
        it.path = e.path;
        it.icon = e.icon.isEmpty() ? QString() : IconSource::fileUrl(e.icon);
        inv.items.append(it);
    }
    return inv;
}

QFuture<Inventory> GamesBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> GamesBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> GamesBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> GamesBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> GamesBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *GamesBackend::execute(const InstallPlan &)
{
    return nullptr; // the launcher does the changing
}

QStringList GamesBackend::files(const Item &item) const
{
    return {item.path};
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/containers/ContainerBackend.h"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QtConcurrent>

namespace Wrangler
{
ContainerBackend::ContainerBackend(const QList<ContainerEngine> &engines, QObject *parent)
    : Backend(parent), m_engines(engines)
{
}

QString ContainerBackend::itemId(const QString &engine, const ContainerObject &o)
{
    const QString kind = o.type == ContainerObject::Image       ? QStringLiteral("image")
                         : o.type == ContainerObject::Container ? QStringLiteral("container")
                                                                : QStringLiteral("volume");
    return engine + QLatin1Char(':') + kind + QLatin1Char(':') + o.id;
}

ContainerBackend::Parsed ContainerBackend::parseItemId(const QString &itemId)
{
    Parsed p;
    const int a = itemId.indexOf(QLatin1Char(':'));
    const int b = a < 0 ? -1 : itemId.indexOf(QLatin1Char(':'), a + 1);
    if (a < 0 || b < 0) {
        return p;
    }
    p.engine = itemId.left(a);
    p.kind = itemId.mid(a + 1, b - a - 1);
    p.id = itemId.mid(b + 1);
    return p;
}

ContainerObject::Type ContainerBackend::typeOf(const QString &kind)
{
    return kind == QLatin1String("container") ? ContainerObject::Container
           : kind == QLatin1String("volume")  ? ContainerObject::Volume
                                              : ContainerObject::Image;
}

Inventory ContainerBackend::readInventory() const
{
    Inventory all;
    for (const ContainerEngine &e : m_engines) {
        const Inventory one = readInventory(e);
        all.items += one.items;
        all.edges += one.edges;
    }
    return all;
}

Inventory ContainerBackend::readInventory(const ContainerEngine &eng) const
{
    Inventory inv;
    if (!eng.available()) {
        return inv;
    }
    const QList<ContainerObject> objects = eng.scan();
    // A container needs its image: that is the link the dependency views show.
    QHash<QString, ItemRef> imageById;
    for (const ContainerObject &o : objects) {
        if (o.type == ContainerObject::Image) {
            imageById.insert(o.id, {Source::Container, itemId(eng.program(), o)});
        }
    }
    const QString engine = eng.displayName();
    for (const ContainerObject &o : objects) {
        Item it;
        it.ref = {Source::Container, itemId(eng.program(), o)};
        it.installedSize = o.size;
        it.kind = Kind::Data;
        it.explicitlyInstalled = true; // things you made or pulled; the leftovers are found by their own wording
        it.origin = engine;
        const QString when =
            o.created > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(o.created).date(), QLocale::ShortFormat)
                          : QString();
        switch (o.type) {
        case ContainerObject::Image: {
            // "localhost/app:dev" -> the name "app", the version "dev".
            QString name = o.name, tag;
            const int colon = name.lastIndexOf(QLatin1Char(':'));
            if (colon > name.lastIndexOf(QLatin1Char('/'))) {
                tag = name.mid(colon + 1);
                name = name.left(colon);
            }
            it.name =
                o.dangling ? QObject::tr("Untagged image %1").arg(o.id.left(12)) : name.section(QLatin1Char('/'), -1);
            it.version = o.dangling ? QString() : tag;
            it.category = QObject::tr("Container images");
            QStringList s{QObject::tr("Image")};
            if (!o.dangling) {
                s << o.name;
            }
            s << (o.usedBy > 0 ? QObject::tr("used by %n container(s)", nullptr, o.usedBy)
                               : QObject::tr("not used by any container"));
            if (o.dangling && o.usedBy == 0) {
                s << QObject::tr("probably left over from a rebuild");
            }
            if (!when.isEmpty()) {
                s << QObject::tr("created %1").arg(when);
            }
            it.summary = s.join(QStringLiteral(" · "));
            break;
        }
        case ContainerObject::Container: {
            it.name = o.name;
            it.version = o.state;
            it.category = QObject::tr("Containers");
            QStringList s{QObject::tr("Container"), QObject::tr("from %1").arg(o.image), o.status};
            if (!o.project.isEmpty()) {
                s << QObject::tr("compose project %1").arg(o.project);
            }
            it.summary = s.join(QStringLiteral(" · "));
            break;
        }
        case ContainerObject::Volume: {
            // A volume a container made for itself is named by a 64-character hash: nobody can read that.
            static const QRegularExpression hashName(QStringLiteral("^[0-9a-f]{64}$"));
            const bool unnamed = hashName.match(o.name).hasMatch();
            it.name = unnamed ? QObject::tr("Unnamed volume %1").arg(o.name.left(12)) : o.name;
            it.category = QObject::tr("Container volumes");
            QStringList s{QObject::tr("Volume"),
                          unnamed ? QObject::tr("made automatically for a container, with no name of its own")
                                  : QObject::tr("data kept outside any container")};
            if (!o.project.isEmpty()) {
                s << QObject::tr("compose project %1").arg(o.project);
            }
            it.summary = s.join(QStringLiteral(" · "));
            it.path = o.mountpoint;
            break;
        }
        }
        inv.items.append(it);
        if (o.type == ContainerObject::Container && imageById.contains(o.imageId)) {
            inv.edges.append({it.ref, imageById.value(o.imageId), EdgeType::Depends, {}});
        }
    }
    return inv;
}

QFuture<Inventory> ContainerBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> ContainerBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> ContainerBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> ContainerBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> ContainerBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *ContainerBackend::execute(const InstallPlan &)
{
    return nullptr; // removal goes through ContainerController, with its own confirmation
}
} // namespace Wrangler

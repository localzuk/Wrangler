// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/snap/SnapBackend.h"

#include "categorise/DesktopFile.h"
#include "model/IconSource.h"

#include <QDir>
#include <QDirIterator>
#include <QFuture>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSet>
#include <QtConcurrent>

namespace Wrangler
{
SnapBackend::SnapBackend(const QString &socketPath, QObject *parent) : Backend(parent), m_socket(socketPath) {}

QByteArray SnapBackend::decodeChunked(const QByteArray &body)
{
    QByteArray out;
    qsizetype pos = 0;
    while (pos < body.size()) {
        const qsizetype eol = body.indexOf("\r\n", pos);
        if (eol < 0) {
            break;
        }
        bool ok = false;
        const qsizetype size = body.mid(pos, eol - pos).split(';').first().trimmed().toLongLong(&ok, 16);
        if (!ok || size == 0) {
            break;
        }
        out += body.mid(eol + 2, size);
        pos = eol + 2 + size + 2;
    }
    return out;
}

SnapBackend::HttpReply SnapBackend::httpRequest(const QString &socketPath, const QByteArray &method,
                                                const QString &path, const QByteArray &body, bool allowInteraction)
{
    HttpReply reply;
    QLocalSocket s;
    s.connectToServer(socketPath);
    if (!s.waitForConnected(2000)) {
        return reply;
    }
    QByteArray req = method + " " + path.toUtf8() +
                     " HTTP/1.1\r\nHost: localhost\r\nAccept: application/json\r\nConnection: close\r\n";
    if (allowInteraction) {
        req += "X-Allow-Interaction: true\r\n"; // lets snapd ask polkit for authorisation
    }
    if (!body.isEmpty() || method == "POST") {
        req += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
    }
    s.write(req + "\r\n" + body);
    s.flush();
    // Interactive requests may wait for a polkit prompt, so give them far longer than a plain read.
    const int timeout = allowInteraction ? 120000 : 5000;
    QByteArray buf;
    while (s.waitForReadyRead(timeout)) {
        buf += s.readAll();
    }
    buf += s.readAll();

    const qsizetype split = buf.indexOf("\r\n\r\n");
    if (split < 0 || !buf.startsWith("HTTP/1.1 ")) {
        return reply;
    }
    reply.status = buf.mid(9, 3).toInt();
    const QByteArray headers = buf.left(split).toLower();
    reply.body = buf.mid(split + 4);
    if (headers.contains("transfer-encoding: chunked")) {
        reply.body = decodeChunked(reply.body);
    }
    return reply;
}

QByteArray SnapBackend::httpGet(const QString &socketPath, const QString &path)
{
    const HttpReply r = httpRequest(socketPath, "GET", path);
    return r.status == 200 ? r.body : QByteArray();
}

Inventory SnapBackend::parse(const QJsonDocument &snaps, const QJsonDocument &connections)
{
    Inventory inv;
    const QJsonArray arr = snaps.object().value(QLatin1String("result")).toArray();
    QSet<QString> installed;
    for (const QJsonValue &v : arr) {
        installed.insert(v.toObject().value(QLatin1String("name")).toString());
    }

    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Item item;
        const QString name = o.value(QLatin1String("name")).toString();
        const QString type = o.value(QLatin1String("type")).toString();
        const bool hasApps = !o.value(QLatin1String("apps")).toArray().isEmpty();
        item.ref = {Source::Snap, name};
        const QString title = o.value(QLatin1String("title")).toString();
        item.name = title.isEmpty() ? name : title;
        item.version = o.value(QLatin1String("version")).toString();
        item.summary = o.value(QLatin1String("summary")).toString();
        item.installedSize = o.value(QLatin1String("installed-size")).toVariant().toLongLong();
        item.confinement = o.value(QLatin1String("confinement")).toString();
        item.origin = o.value(QLatin1String("tracking-channel")).toString();
        if (item.origin.isEmpty()) {
            item.origin = o.value(QLatin1String("channel")).toString();
        }
        item.path = QStringLiteral("/snap/") + name + QStringLiteral("/current");
        const QJsonArray ids = o.value(QLatin1String("common-ids")).toArray();
        if (!ids.isEmpty()) {
            item.appstreamId = ids.first().toString();
        }

        if (type == QLatin1String("app")) {
            item.kind = hasApps ? Kind::Application : Kind::Runtime; // no apps: a content snap
            item.explicitlyInstalled = hasApps;
        } else if (type == QLatin1String("kernel")) {
            item.kind = Kind::KernelBoot;
        } else if (type == QLatin1String("gadget")) {
            item.kind = Kind::DriverFirmware;
        } else {
            item.kind = Kind::Runtime; // base, core, os, snapd
        }

        // Desktop entries exported by snapd: /var/lib/snapd/desktop/applications/<snap>_<app>.desktop
        const QDir deskDir(QStringLiteral("/var/lib/snapd/desktop/applications"));
        const QStringList desks = deskDir.entryList({name + QStringLiteral("_*.desktop")}, QDir::Files);
        QString desktopIcon;
        for (const QString &d : desks) {
            const DesktopInfo info = parseDesktopFile(deskDir.filePath(d));
            if (desktopIcon.isEmpty()) {
                desktopIcon = info.icon;
            }
            if (info.valid && !info.noDisplay) {
                item.hasDesktopEntry = true;
                item.terminalApp = item.terminalApp || info.terminal;
                item.desktopCategories << info.categories;
            }
        }
        item.icon = IconSource::forSnap(name, o.value(QLatin1String("icon")).toString(), desktopIcon);
        inv.items.append(item);

        const QString base = o.value(QLatin1String("base")).toString();
        if (!base.isEmpty() && installed.contains(base)) {
            inv.edges.append({{Source::Snap, name}, {Source::Snap, base}, EdgeType::SnapBase, {}});
        }
    }

    // Content connections: plug snap depends on slot snap.
    QSet<QString> seen;
    const QJsonArray est =
        connections.object().value(QLatin1String("result")).toObject().value(QLatin1String("established")).toArray();
    for (const QJsonValue &v : est) {
        const QJsonObject c = v.toObject();
        if (c.value(QLatin1String("interface")).toString() != QLatin1String("content")) {
            continue;
        }
        const QString from = c.value(QLatin1String("plug")).toObject().value(QLatin1String("snap")).toString();
        const QString to = c.value(QLatin1String("slot")).toObject().value(QLatin1String("snap")).toString();
        if (from != to && installed.contains(from) && installed.contains(to) &&
            !seen.contains(from + QLatin1Char('>') + to)) {
            seen.insert(from + QLatin1Char('>') + to);
            inv.edges.append({{Source::Snap, from}, {Source::Snap, to}, EdgeType::SnapContent, {}});
        }
    }
    return inv;
}

Inventory SnapBackend::readInventory() const
{
    const QByteArray snaps = httpGet(m_socket, QStringLiteral("/v2/snaps"));
    if (snaps.isEmpty()) {
        return {};
    }
    const QByteArray conns = httpGet(m_socket, QStringLiteral("/v2/connections"));
    return parse(QJsonDocument::fromJson(snaps), QJsonDocument::fromJson(conns));
}

QFuture<Inventory> SnapBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> SnapBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> SnapBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> SnapBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> SnapBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *SnapBackend::execute(const InstallPlan &)
{
    return nullptr;
}

QStringList SnapBackend::files(const Item &item) const
{
    QStringList out;
    const QDir dir(item.path);
    QDirIterator it(item.path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext() && out.size() < 20000) {
        out << QLatin1Char('/') + dir.relativeFilePath(it.next());
    }
    out.sort();
    return out;
}
} // namespace Wrangler

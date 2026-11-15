// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backends/Backend.h"
#include "jobs/PendingWork.h"

#include <QJsonDocument>

namespace Wrangler
{
// Read-only snap inventory via the snapd REST API on /run/snapd.socket.
class SnapBackend : public Backend
{
    Q_OBJECT
  public:
    explicit SnapBackend(const QString &socketPath = QStringLiteral("/run/snapd.socket"), QObject *parent = nullptr);

    Source source() const override { return Source::Snap; }
    QFuture<Inventory> loadInstalled() override;
    QFuture<QList<CatalogEntry>> loadCatalog() override;
    QFuture<InstallPlan> planInstall(const QList<ItemRef> &refs) override;
    QFuture<InstallPlan> planRemove(const QList<ItemRef> &refs, RemoveMode mode) override;
    QFuture<InstallPlan> planUpdate(const QList<ItemRef> &refs = {}) override;
    Job *execute(const InstallPlan &plan) override;
    QStringList files(const Item &item) const override;

    Inventory readInventory() const;

    // Parsing is separate so tests can feed recorded snapd JSON.
    static Inventory parse(const QJsonDocument &snaps, const QJsonDocument &connections);
    struct HttpReply {
        int status = 0; // 0: could not connect
        QByteArray body;
    };
    // Minimal HTTP/1.1 over a unix socket; the body is decoded (chunked or not).
    static HttpReply httpRequest(const QString &socketPath, const QByteArray &method, const QString &path,
                                 const QByteArray &body = {}, bool allowInteraction = false);
    static QByteArray httpGet(const QString &socketPath, const QString &path);
    static QByteArray decodeChunked(const QByteArray &body);

  private:
    QString m_socket;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

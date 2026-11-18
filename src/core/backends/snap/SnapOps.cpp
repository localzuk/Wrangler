// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/snap/SnapOps.h"

#include "backends/snap/SnapBackend.h"
#include "catalog/SnapCatalog.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QThread>

namespace Wrangler::SnapOps
{
namespace
{
bool validSnapName(const QString &n)
{
    static const QRegularExpression re(QStringLiteral("^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?$"));
    return n.size() <= 40 && re.match(n).hasMatch();
}
bool validRevision(const QString &r)
{
    static const QRegularExpression re(QStringLiteral("^x?[0-9]+$"));
    return r.isEmpty() || re.match(r).hasMatch();
}
} // namespace

QList<SnapRevision> disabledRevisions(const QString &socketPath)
{
    QList<SnapRevision> out;
    const QByteArray body = SnapBackend::httpGet(socketPath, QStringLiteral("/v2/snaps?select=all"));
    for (const QJsonValue &v : QJsonDocument::fromJson(body).object().value(QLatin1String("result")).toArray()) {
        const QJsonObject o = v.toObject();
        // snapd reports the revision in use as "active" and the leftovers as "installed".
        if (o.value(QLatin1String("status")).toString() != QLatin1String("installed")) {
            continue;
        }
        SnapRevision r;
        r.name = o.value(QLatin1String("name")).toString();
        r.revision = o.value(QLatin1String("revision")).toString();
        r.version = o.value(QLatin1String("version")).toString();
        r.size = o.value(QLatin1String("installed-size")).toVariant().toLongLong();
        r.active = false;
        out.append(r);
    }
    return out;
}

QStringList commandLines(const QString &name, const QString &revision, bool purge)
{
    QString cmd = QStringLiteral("snap remove ");
    if (purge) {
        cmd += QStringLiteral("--purge ");
    }
    if (!revision.isEmpty()) {
        cmd += QStringLiteral("--revision=%1 ").arg(revision);
    }
    return {cmd + name};
}

namespace
{
JobOutcome runChange(const QString &socket, const QString &name, const QJsonObject &req, const QString &doneText,
                     const QString &verb, Job &job, const QString &pathOverride = {})
{
    if (job.cancelRequested()) {
        return {false, QObject::tr("Cancelled")};
    }
    const QString path = pathOverride.isEmpty() ? QStringLiteral("/v2/snaps/") + name : pathOverride;
    const SnapBackend::HttpReply started =
        SnapBackend::httpRequest(socket, "POST", path, QJsonDocument(req).toJson(QJsonDocument::Compact), true);
    if (started.status == 0) {
        return {false, QObject::tr("Could not reach snapd at %1").arg(socket)};
    }
    const QJsonObject startObj = QJsonDocument::fromJson(started.body).object();
    if (started.status != 202) {
        const QString msg =
            startObj.value(QLatin1String("result")).toObject().value(QLatin1String("message")).toString();
        return {false, QObject::tr("snapd refused: %1").arg(msg.isEmpty() ? QString::number(started.status) : msg)};
    }
    const QString change = startObj.value(QLatin1String("change")).toString();
    if (change.isEmpty()) {
        return {false, QObject::tr("snapd did not return a change to follow")};
    }

    // Follow the change until snapd says it is ready. A cancel asks snapd to abort the change; snapd undoes what it
    // can and the change still ends with a status, which decides what we report.
    QString lastLine;
    RateTracker tracker;
    bool abortSent = false;
    for (int polls = 0; polls < 7200; ++polls) {
        if (job.cancelRequested() && !abortSent) {
            abortSent = true;
            job.log(QObject::tr("asking snapd to stop"));
            const SnapBackend::HttpReply a =
                SnapBackend::httpRequest(socket, "POST", QStringLiteral("/v2/changes/") + change,
                                         QJsonDocument(QJsonObject{{QStringLiteral("action"), QStringLiteral("abort")}})
                                             .toJson(QJsonDocument::Compact));
            if (a.status != 200) {
                job.log(QObject::tr("snapd cannot stop this change any more; waiting for it to finish"));
            }
        }
        const SnapBackend::HttpReply r =
            SnapBackend::httpRequest(socket, "GET", QStringLiteral("/v2/changes/") + change);
        if (r.status != 200) {
            return {false, QObject::tr("Lost contact with snapd while %1 %2").arg(verb, name)};
        }
        const QJsonObject res = QJsonDocument::fromJson(r.body).object().value(QLatin1String("result")).toObject();
        int tasks = 0, tasksDone = 0;
        QString doing;
        qint64 bytesDone = -1, bytesTotal = -1;
        for (const QJsonValue &t : res.value(QLatin1String("tasks")).toArray()) {
            const QJsonObject task = t.toObject();
            const QJsonObject prog = task.value(QLatin1String("progress")).toObject();
            const QString state = task.value(QLatin1String("status")).toString();
            ++tasks;
            tasksDone += state == QLatin1String("Done");
            if (state == QLatin1String("Doing")) {
                doing = task.value(QLatin1String("summary")).toString();
                if (doing != lastLine) {
                    job.log(doing);
                    lastLine = doing;
                }
                // Only the download task counts bytes; the others count steps of their own.
                if (task.value(QLatin1String("kind")).toString() == QLatin1String("download-snap")) {
                    bytesDone = qint64(prog.value(QLatin1String("done")).toDouble());
                    bytesTotal = qint64(prog.value(QLatin1String("total")).toDouble());
                }
            }
        }
        if (tasks > 0) {
            const bool downloading = bytesTotal > 0;
            const double rate = downloading ? tracker.update(bytesDone) : 0;
            job.reportStatus(
                {{QStringLiteral("phase"), downloading ? QStringLiteral("download") : QStringLiteral("work")},
                 {QStringLiteral("text"), doing},
                 {QStringLiteral("done"), double(downloading ? bytesDone : -1)},
                 {QStringLiteral("total"), double(downloading ? bytesTotal : -1)},
                 {QStringLiteral("rate"), rate},
                 {QStringLiteral("step"), qMin(tasksDone + 1, tasks)},
                 {QStringLiteral("steps"), tasks},
                 {QStringLiteral("percent"),
                  downloading ? int(bytesDone * 100 / bytesTotal) : tasksDone * 100 / tasks}});
            job.reportProgress(downloading ? int(bytesDone * 100 / bytesTotal) : tasksDone * 100 / tasks);
        }
        if (res.value(QLatin1String("ready")).toBool()) {
            if (res.value(QLatin1String("status")).toString() == QLatin1String("Done")) {
                return {true, doneText};
            }
            if (abortSent) {
                return {false, QObject::tr("Cancelled")};
            }
            const QString err = res.value(QLatin1String("err")).toString();
            return {false, QObject::tr("snapd could not finish %1 %2: %3")
                               .arg(verb, name, err.isEmpty() ? res.value(QLatin1String("status")).toString() : err)};
        }
        QThread::msleep(1000);
    }
    return {false, QObject::tr("Timed out waiting for snapd")};
}
} // namespace

JobOutcome remove(const QString &socket, const QString &name, const QString &revision, bool purge, Job &job)
{
    if (!validSnapName(name) || !validRevision(revision)) {
        return {false, QObject::tr("\"%1\" is not a valid snap name or revision").arg(name)};
    }
    QJsonObject req{{QStringLiteral("action"), QStringLiteral("remove")}};
    if (!revision.isEmpty()) {
        req[QStringLiteral("revision")] = revision;
    }
    if (purge) {
        req[QStringLiteral("purge")] = true;
    }
    job.log(QObject::tr("asking snapd to remove %1%2")
                .arg(name, revision.isEmpty() ? QString() : QStringLiteral(" (revision %1)").arg(revision)));
    return runChange(socket, name, req, QObject::tr("Removed %1").arg(name), QObject::tr("removing"), job);
}

QStringList installCommandLines(const QString &name, const QString &channel, bool classic)
{
    QString cmd = QStringLiteral("snap install ");
    if (!channel.isEmpty() && channel != QLatin1String("latest/stable") && channel != QLatin1String("stable")) {
        cmd += QStringLiteral("--channel=%1 ").arg(channel);
    }
    if (classic) {
        cmd += QStringLiteral("--classic ");
    }
    return {cmd + name};
}

JobOutcome install(const QString &socket, const QString &name, const QString &channel, bool classic, Job &job)
{
    static const QRegularExpression chan(QStringLiteral("^[A-Za-z0-9._/-]{0,60}$"));
    if (!validSnapName(name) || !chan.match(channel).hasMatch()) {
        return {false, QObject::tr("\"%1\" is not a valid snap name or channel").arg(name)};
    }
    QJsonObject req{{QStringLiteral("action"), QStringLiteral("install")}};
    if (!channel.isEmpty()) {
        req[QStringLiteral("channel")] = channel;
    }
    if (classic) {
        req[QStringLiteral("classic")] = true;
    }
    job.log(QObject::tr("asking snapd to install %1").arg(name));
    return runChange(socket, name, req, QObject::tr("Installed %1").arg(name), QObject::tr("installing"), job);
}

QList<SnapUpdate> refreshCandidates(const QString &socket)
{
    QList<SnapUpdate> out;
    QHash<QString, QPair<QString, QString>> installed; // name -> (version, revision)
    for (const QJsonValue &v : QJsonDocument::fromJson(SnapBackend::httpGet(socket, QStringLiteral("/v2/snaps")))
                                   .object()
                                   .value(QLatin1String("result"))
                                   .toArray()) {
        const QJsonObject o = v.toObject();
        installed.insert(o.value(QLatin1String("name")).toString(),
                         {o.value(QLatin1String("version")).toString(), o.value(QLatin1String("revision")).toString()});
    }
    for (const QJsonValue &v :
         QJsonDocument::fromJson(SnapBackend::httpGet(socket, QStringLiteral("/v2/find?select=refresh")))
             .object()
             .value(QLatin1String("result"))
             .toArray()) {
        const QJsonObject o = v.toObject();
        SnapUpdate u;
        u.name = o.value(QLatin1String("name")).toString();
        if (!installed.contains(u.name)) {
            continue;
        }
        u.version = o.value(QLatin1String("version")).toString();
        u.revision = o.value(QLatin1String("revision")).toString();
        u.currentVersion = installed.value(u.name).first;
        u.currentRevision = installed.value(u.name).second;
        u.channel = o.value(QLatin1String("channel")).toString();
        u.downloadSize = o.value(QLatin1String("download-size")).toVariant().toLongLong();
        if (u.revision != u.currentRevision) { // the store's answer can include what is already current
            out.append(u);
        }
    }
    return out;
}

QStringList refreshCommandLines(const QStringList &names)
{
    return {names.isEmpty() ? QStringLiteral("snap refresh")
                            : QStringLiteral("snap refresh ") + names.join(QLatin1Char(' '))};
}

JobOutcome refresh(const QString &socket, const QStringList &names, Job &job)
{
    for (const QString &n : names) {
        if (!validSnapName(n)) {
            return {false, QObject::tr("\"%1\" is not a valid snap name").arg(n)};
        }
    }
    QJsonObject req{{QStringLiteral("action"), QStringLiteral("refresh")}};
    if (!names.isEmpty()) {
        req[QStringLiteral("snaps")] = QJsonArray::fromStringList(names);
    }
    job.log(names.isEmpty() ? QObject::tr("asking snapd to refresh every snap")
                            : QObject::tr("asking snapd to refresh %1").arg(names.join(QStringLiteral(", "))));
    return runChange(socket, names.join(QLatin1Char(',')), req, QObject::tr("Snaps refreshed"),
                     QObject::tr("refreshing"), job, QStringLiteral("/v2/snaps"));
}

SnapPlan planInstall(const QString &socket, const QString &name)
{
    SnapPlan plan;
    if (!validSnapName(name)) {
        plan.error = QObject::tr("\"%1\" is not a valid snap name").arg(name);
        return plan;
    }
    auto find = [&](const QString &n) {
        const QByteArray body = SnapBackend::httpGet(socket, QStringLiteral("/v2/find?name=") + n);
        const QList<CatalogEntry> hits = parseSnapFind(body);
        for (const CatalogEntry &h : hits) {
            if (h.ref.id == n) {
                return h;
            }
        }
        return CatalogEntry();
    };
    const CatalogEntry snap = find(name);
    if (snap.ref.id.isEmpty()) {
        plan.error = QObject::tr("The Snap store did not return \"%1\" (offline, or it does not exist)").arg(name);
        return plan;
    }
    // What is installed already decides whether the base is new.
    QSet<QString> installed;
    for (const QJsonValue &v : QJsonDocument::fromJson(SnapBackend::httpGet(socket, QStringLiteral("/v2/snaps")))
                                   .object()
                                   .value(QLatin1String("result"))
                                   .toArray()) {
        installed.insert(v.toObject().value(QLatin1String("name")).toString());
    }
    if (installed.contains(name)) {
        plan.error = QObject::tr("%1 is already installed").arg(name);
        return plan;
    }
    plan.confinement = snap.confinement;
    plan.publisher = snap.publisher;
    plan.parts.append({name, QStringLiteral("snap"), snap.version, snap.origin, snap.downloadSize});
    plan.downloadBytes = snap.downloadSize;
    const QString base = snap.base.isEmpty() ? QStringLiteral("core") : snap.base;
    if (base != QLatin1String("bare") && !installed.contains(base)) {
        const CatalogEntry b = find(base);
        plan.parts.append({base, QStringLiteral("base"), b.version, b.origin, b.downloadSize});
        plan.downloadBytes += b.downloadSize;
    }
    if (snap.confinement == QLatin1String("classic")) {
        plan.warnings << QObject::tr(
            "This snap uses classic confinement: it is not sandboxed and has full access to your files.");
    } else if (snap.confinement == QLatin1String("devmode")) {
        plan.warnings << QObject::tr(
            "This snap runs in developer mode: its sandbox only logs violations instead of blocking them.");
    }
    plan.warnings << QObject::tr(
        "snapd may also install default content snaps (themes, GNOME runtimes) the store does not list in advance.");
    plan.ok = true;
    return plan;
}
} // namespace Wrangler::SnapOps

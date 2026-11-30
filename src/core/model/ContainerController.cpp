// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/ContainerController.h"

#include "backends/containers/ContainerBackend.h"
#include "containers/ContainerJobs.h"

#include <QFutureWatcher>
#include <QLocale>
#include <QtConcurrent>

namespace Wrangler
{
ContainerController::ContainerController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                                         const QList<ContainerEngine> &engines, QObject *parent)
    : QObject(parent), m_inventory(inventory), m_queue(queue), m_exec(executors), m_engines(engines)
{
}

ContainerEngine ContainerController::engineFor(const QString &program) const
{
    for (const ContainerEngine &e : m_engines) {
        if (e.program() == program) {
            return e;
        }
    }
    return ContainerEngine(program);
}

QVariantMap ContainerController::preview(const QString &refKey) const
{
    const ItemRef ref = m_inventory->itemRef(refKey);
    const ContainerBackend::Parsed p = ContainerBackend::parseItemId(ref.id);
    return previewOf(ref, m_inventory->details(refKey), engineFor(p.engine));
}

void ContainerController::loadPreview(const QString &refKey)
{
    // The inventory is read here; the engine is asked on a worker thread (it may be slow to answer, or not running).
    const ItemRef ref = m_inventory->itemRef(refKey);
    const ContainerBackend::Parsed p = ContainerBackend::parseItemId(ref.id);
    auto *w = new QFutureWatcher<QVariantMap>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, refKey] {
        w->deleteLater();
        Q_EMIT previewLoaded(refKey, w->result());
    });
    w->setFuture(m_work.track(QtConcurrent::run(
        [ref, d = m_inventory->details(refKey), engine = engineFor(p.engine)] { return previewOf(ref, d, engine); })));
}

QVariantMap ContainerController::previewOf(const ItemRef &ref, const QVariantMap &d, const ContainerEngine &engine)
{
    QVariantMap out{
        {QStringLiteral("ok"), false}, {QStringLiteral("blocked"), false}, {QStringLiteral("danger"), false}};
    if (ref.source != Source::Container) {
        out[QStringLiteral("body")] = tr("This is not something a container engine holds.");
        return out;
    }
    const ContainerBackend::Parsed p = ContainerBackend::parseItemId(ref.id);
    const ContainerObject::Type type = ContainerBackend::typeOf(p.kind);
    const QString name = d.value(QStringLiteral("name")).toString();
    const QString size = QLocale().formattedDataSize(d.value(QStringLiteral("installedSize")).toLongLong());
    QStringList blockers, names; // names: an image carrying several is removed by all of them
    QString title, body;
    switch (type) {
    case ContainerObject::Image: {
        title = tr("Remove the image %1?").arg(name);
        const QStringList users = engine.containersUsingImage(p.id);
        if (!users.isEmpty()) {
            blockers << tr("It is used by %n container(s): %1. Remove those first.", nullptr, int(users.size()))
                            .arg(users.join(QStringLiteral(", ")));
        }
        body =
            tr("Removes the image, freeing about %1. Anything that needs it later is pulled or built again.").arg(size);
        names = engine.imageNames(p.id);
        if (names.size() > 1) {
            body += QLatin1Char(' ') + tr("It has %n names (%1) and all of them go.", nullptr, int(names.size()))
                                           .arg(names.join(QStringLiteral(", ")));
        }
        break;
    }
    case ContainerObject::Container: {
        title = tr("Remove the container %1?").arg(name);
        const QString state = QString::fromUtf8(engine.run({QStringLiteral("inspect"), QStringLiteral("--format"),
                                                            QStringLiteral("{{.State.Status}}"), p.id}))
                                  .trimmed();
        if (state == QLatin1String("running") || state == QLatin1String("paused")) {
            blockers << tr("It is %1. Stop it first.").arg(state);
        }
        body = tr("Removes the container and anything it wrote inside itself (%1). Its volumes and its image stay.")
                   .arg(size);
        break;
    }
    case ContainerObject::Volume: {
        title = tr("Remove the volume %1?").arg(name);
        const QStringList users = engine.containersUsingVolume(p.id);
        if (!users.isEmpty()) {
            blockers << tr("It is used by %n container(s): %1. Remove those first.", nullptr, int(users.size()))
                            .arg(users.join(QStringLiteral(", ")));
        }
        body = tr("Deletes the volume and all the data in it (%1). This cannot be undone.").arg(size);
        out[QStringLiteral("danger")] = true;
        break;
    }
    }
    out[QStringLiteral("ok")] = true;
    out[QStringLiteral("title")] = title;
    out[QStringLiteral("kind")] = p.kind;
    out[QStringLiteral("name")] = name;
    out[QStringLiteral("body")] = body;
    out[QStringLiteral("blockers")] = blockers;
    out[QStringLiteral("blocked")] = !blockers.isEmpty();
    out[QStringLiteral("command")] = engine.removeCommandLine(type, names.size() > 1 ? names : QStringList{p.id});
    out[QStringLiteral("size")] = d.value(QStringLiteral("installedSize"));
    return out;
}

int ContainerController::remove(const QString &refKey)
{
    const QVariantMap pv = preview(refKey); // asked again now: what stood in the way a minute ago may have changed
    if (!pv.value(QStringLiteral("ok")).toBool()) {
        Q_EMIT notice(pv.value(QStringLiteral("body")).toString());
        return 0;
    }
    if (pv.value(QStringLiteral("blocked")).toBool()) {
        Q_EMIT notice(pv.value(QStringLiteral("blockers")).toStringList().join(QLatin1Char(' ')));
        return 0;
    }
    const ContainerBackend::Parsed p = ContainerBackend::parseItemId(m_inventory->itemRef(refKey).id);
    const ContainerObject::Type type = ContainerBackend::typeOf(p.kind);
    const ContainerEngine engine = engineFor(p.engine);
    QStringList targets{p.id};
    if (type == ContainerObject::Image) {
        const QStringList names = engine.imageNames(p.id);
        if (names.size() > 1) {
            targets = names;
        }
    }
    const bool dry = m_exec.mode() == Executors::DryRun;
    return m_queue->enqueue(
        tr("Remove %1 %2").arg(p.kind, pv.value(QStringLiteral("name")).toString()), Source::Container,
        [engine, type, targets, dry] { return makeContainerRemovalJob(engine, type, targets, dry); },
        {pv.value(QStringLiteral("command")).toString()});
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "containers/ContainerJobs.h"

namespace Wrangler
{
Job *makeContainerRemovalJob(const ContainerEngine &engine, ContainerObject::Type type, const QStringList &ids,
                             bool dryRun)
{
    if (dryRun) {
        return new DryRunJob({engine.removeCommandLine(type, ids)});
    }
    return new FunctionJob([engine, type, ids](Job &job) {
        job.log(engine.removeCommandLine(type, ids));
        bool ok = false;
        QByteArray errors;
        const QByteArray out = engine.run(engine.removeArgs(type, ids), &ok, &errors);
        for (const QByteArray &line : out.split('\n')) {
            if (!line.trimmed().isEmpty()) {
                job.log(QString::fromUtf8(line).trimmed());
            }
        }
        for (const QByteArray &line : errors.split('\n')) {
            if (!line.trimmed().isEmpty()) {
                job.log(QString::fromUtf8(line).trimmed());
            }
        }
        if (ok) {
            return JobOutcome{true, QObject::tr("Removed %n item(s)", nullptr, int(ids.size()))};
        }
        // The engine's own first complaint is the clearest reason ("image is in use by a container").
        const QString why = QString::fromUtf8(errors).split(QLatin1Char('\n'), Qt::SkipEmptyParts).value(0).trimmed();
        return JobOutcome{false, why.isEmpty() ? QObject::tr("%1 could not remove it").arg(engine.displayName()) : why};
    });
}
} // namespace Wrangler

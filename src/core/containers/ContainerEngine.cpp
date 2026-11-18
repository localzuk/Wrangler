// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "containers/ContainerEngine.h"

#include "games/GameScanner.h" // directorySize

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

namespace Wrangler
{
namespace
{
QJsonArray arrayOf(const QByteArray &json)
{
    return QJsonDocument::fromJson(json).array();
}

QString project(const QJsonObject &labels)
{
    for (const char *key : {"io.podman.compose.project", "com.docker.compose.project"}) {
        const QString p = labels.value(QLatin1String(key)).toString();
        if (!p.isEmpty()) {
            return p;
        }
    }
    return {};
}
} // namespace

ContainerEngine::ContainerEngine(const QString &program, Runner runner)
    : m_program(program), m_runner(std::move(runner)), m_custom(static_cast<bool>(m_runner))
{
    if (!m_runner) {
        m_runner = [program](const QStringList &args, bool *ok, QByteArray *errors) {
            QProcess p;
            p.start(program, args);
            const bool done = p.waitForStarted(5000) && p.waitForFinished(30000);
            if (!done) {
                p.kill();
                p.waitForFinished(1000);
            }
            if (ok) {
                *ok = done && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
            }
            if (errors) {
                *errors = p.readAllStandardError();
            }
            return p.readAllStandardOutput();
        };
    }
}

QString ContainerEngine::displayName() const
{
    return m_program == QLatin1String("podman") ? QStringLiteral("Podman") : m_program;
}

bool ContainerEngine::available() const
{
    return m_custom || !QStandardPaths::findExecutable(m_program).isEmpty();
}

QList<ContainerObject> ContainerEngine::scanImages() const
{
    return parseImages(run({QStringLiteral("images"), QStringLiteral("--format"), QStringLiteral("json")}));
}

QByteArray ContainerEngine::run(const QStringList &args, bool *ok, QByteArray *errors) const
{
    bool good = false;
    const QByteArray out = m_runner(args, &good, errors);
    if (ok) {
        *ok = good;
    }
    return out;
}

QList<ContainerObject> ContainerEngine::parseImages(const QByteArray &json)
{
    QList<ContainerObject> out;
    for (const QJsonValue &v : arrayOf(json)) {
        const QJsonObject o = v.toObject();
        ContainerObject c;
        c.type = ContainerObject::Image;
        c.id = o.value(QStringLiteral("Id")).toString();
        if (c.id.isEmpty()) {
            continue;
        }
        const QJsonArray names = o.value(QStringLiteral("Names")).toArray();
        for (const QJsonValue &n : names) {
            if (c.name.isEmpty()) {
                c.name = n.toString();
            } else {
                c.otherNames << n.toString();
            }
        }
        c.dangling = c.name.isEmpty(); // untagged: nothing refers to it by name
        c.size = qint64(o.value(QStringLiteral("Size")).toDouble());
        c.usedBy = o.value(QStringLiteral("Containers")).toInt();
        c.created = qint64(o.value(QStringLiteral("Created")).toDouble());
        out.append(c);
    }
    return out;
}

QList<ContainerObject> ContainerEngine::parseContainers(const QByteArray &json)
{
    QList<ContainerObject> out;
    for (const QJsonValue &v : arrayOf(json)) {
        const QJsonObject o = v.toObject();
        ContainerObject c;
        c.type = ContainerObject::Container;
        c.id = o.value(QStringLiteral("Id")).toString();
        if (c.id.isEmpty()) {
            continue;
        }
        const QJsonArray names = o.value(QStringLiteral("Names")).toArray();
        c.name = names.isEmpty() ? c.id.left(12) : names.first().toString();
        c.image = o.value(QStringLiteral("Image")).toString();
        c.imageId = o.value(QStringLiteral("ImageID")).toString();
        c.state = o.value(QStringLiteral("State")).toString();
        c.status = o.value(QStringLiteral("Status")).toString();
        c.project = project(o.value(QStringLiteral("Labels")).toObject());
        // Only what the container wrote itself is its own: the image underneath is counted in the image.
        c.size = qint64(o.value(QStringLiteral("Size")).toObject().value(QStringLiteral("rwSize")).toDouble());
        c.created = qint64(o.value(QStringLiteral("Created")).toDouble());
        out.append(c);
    }
    return out;
}

QList<ContainerObject> ContainerEngine::parseVolumes(const QByteArray &json)
{
    QList<ContainerObject> out;
    for (const QJsonValue &v : arrayOf(json)) {
        const QJsonObject o = v.toObject();
        ContainerObject c;
        c.type = ContainerObject::Volume;
        c.id = c.name = o.value(QStringLiteral("Name")).toString();
        if (c.id.isEmpty()) {
            continue;
        }
        c.mountpoint = o.value(QStringLiteral("Mountpoint")).toString();
        c.project = project(o.value(QStringLiteral("Labels")).toObject());
        out.append(c);
    }
    return out;
}

QList<ContainerObject> ContainerEngine::scan() const
{
    QList<ContainerObject> out;
    bool ok = false;
    out += parseImages(run({QStringLiteral("images"), QStringLiteral("--format"), QStringLiteral("json")}, &ok));
    if (!ok) {
        return {}; // the engine is missing or not answering: show nothing rather than half of it
    }
    out += parseContainers(run({QStringLiteral("ps"), QStringLiteral("-a"), QStringLiteral("--size"),
                                QStringLiteral("--format"), QStringLiteral("json")}));
    QList<ContainerObject> volumes = parseVolumes(
        run({QStringLiteral("volume"), QStringLiteral("ls"), QStringLiteral("--format"), QStringLiteral("json")}));
    for (ContainerObject &v : volumes) {
        v.size = qMax<qint64>(0, directorySize(v.mountpoint));
    }
    return out + volumes;
}

QStringList ContainerEngine::containersUsingImage(const QString &imageId) const
{
    const QByteArray out =
        run({QStringLiteral("ps"), QStringLiteral("-a"), QStringLiteral("--filter"),
             QStringLiteral("ancestor=") + imageId, QStringLiteral("--format"), QStringLiteral("{{.Names}}")});
    return QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

QStringList ContainerEngine::containersUsingVolume(const QString &volume) const
{
    const QByteArray out =
        run({QStringLiteral("ps"), QStringLiteral("-a"), QStringLiteral("--filter"), QStringLiteral("volume=") + volume,
             QStringLiteral("--format"), QStringLiteral("{{.Names}}")});
    return QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

QStringList ContainerEngine::removeArgs(ContainerObject::Type type, const QStringList &ids) const
{
    QStringList args;
    switch (type) {
    case ContainerObject::Image:
        args = {QStringLiteral("rmi")};
        break;
    case ContainerObject::Container:
        args = {QStringLiteral("rm")};
        break;
    case ContainerObject::Volume:
        args = {QStringLiteral("volume"), QStringLiteral("rm")};
        break;
    }
    return args + ids; // never --force: the engine refuses what is in use, and that refusal is the safety
}

QString ContainerEngine::removeCommandLine(ContainerObject::Type type, const QStringList &ids) const
{
    QStringList shown;
    for (const QString &i : ids) {
        shown << (i.size() == 64 ? i.left(12) : i);
    }
    return m_program + QLatin1Char(' ') + removeArgs(type, shown).join(QLatin1Char(' '));
}
} // namespace Wrangler

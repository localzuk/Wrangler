// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "containers/ContainerEngine.h"

#include "games/GameScanner.h" // directorySize

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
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
    return m_program == QLatin1String("podman")   ? QStringLiteral("Podman")
           : m_program == QLatin1String("docker") ? QStringLiteral("Docker")
                                                  : m_program;
}

QList<ContainerEngine> ContainerEngine::installed()
{
    QList<ContainerEngine> out;
    for (const ContainerEngine &e : {podman(), docker()}) {
        if (e.available()) {
            out.append(e);
        }
    }
    return out;
}

QStringList ContainerEngine::lines(const QStringList &args, bool *ok) const
{
    QStringList out;
    const QString text = QString::fromUtf8(run(args, ok));
    for (const QString &l : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString t = l.trimmed();
        if (!t.isEmpty() && !out.contains(t)) {
            out << t;
        }
    }
    return out;
}

namespace
{
QString bare(const QString &id) // docker writes "sha256:<hex>"; podman, and the commands, are happy with the hex
{
    return id.startsWith(QLatin1String("sha256:")) ? id.mid(7) : id;
}

qint64 secsOf(const QJsonValue &v)
{
    if (v.isDouble()) {
        return qint64(v.toDouble());
    }
    const QDateTime t = QDateTime::fromString(v.toString(), Qt::ISODate);
    return t.isValid() ? t.toSecsSinceEpoch() : 0;
}
} // namespace

qint64 ContainerEngine::parseSize(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([0-9.]+)\\s*([kKMGTP]?)B?\\s*$"));
    const auto m = re.match(text);
    if (!m.hasMatch()) {
        return 0;
    }
    double v = m.captured(1).toDouble();
    const QString u = m.captured(2).toUpper();
    for (const QChar c : QStringLiteral("KMGTP")) {
        if (u == QString(c)) {
            for (int i = 0; i <= QStringLiteral("KMGTP").indexOf(c); ++i) {
                v *= 1000.0;
            }
            break;
        }
    }
    return qint64(v);
}

QList<ContainerObject> ContainerEngine::parseDockerImages(const QByteArray &json)
{
    QList<ContainerObject> out;
    for (const QJsonValue &v : arrayOf(json)) {
        const QJsonObject o = v.toObject();
        ContainerObject c;
        c.type = ContainerObject::Image;
        c.id = bare(o.value(QStringLiteral("Id")).toString());
        if (c.id.isEmpty()) {
            continue;
        }
        for (const QJsonValue &t : o.value(QStringLiteral("RepoTags")).toArray()) {
            const QString tag = t.toString();
            if (tag.isEmpty() || tag.startsWith(QLatin1String("<none>"))) {
                continue;
            }
            if (c.name.isEmpty()) {
                c.name = tag;
            } else {
                c.otherNames << tag;
            }
        }
        c.dangling = c.name.isEmpty();
        c.size = qint64(o.value(QStringLiteral("Size")).toDouble());
        c.created = secsOf(o.value(QStringLiteral("Created")));
        out.append(c);
    }
    return out;
}

QList<ContainerObject> ContainerEngine::parseDockerContainers(const QByteArray &json)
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
        QString name = o.value(QStringLiteral("Name")).toString();
        if (name.startsWith(QLatin1Char('/'))) {
            name.remove(0, 1);
        }
        c.name = name.isEmpty() ? c.id.left(12) : name;
        const QJsonObject config = o.value(QStringLiteral("Config")).toObject();
        c.image = config.value(QStringLiteral("Image")).toString();
        c.imageId = bare(o.value(QStringLiteral("Image")).toString());
        const QJsonObject state = o.value(QStringLiteral("State")).toObject();
        c.state = state.value(QStringLiteral("Status")).toString();
        c.status = c.state;
        c.project = project(config.value(QStringLiteral("Labels")).toObject());
        c.size = qint64(o.value(QStringLiteral("SizeRw")).toDouble());
        c.created = secsOf(o.value(QStringLiteral("Created")));
        out.append(c);
    }
    return out;
}

QList<ContainerObject> ContainerEngine::parseDockerVolumes(const QByteArray &json)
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
        c.created = secsOf(o.value(QStringLiteral("CreatedAt")));
        out.append(c);
    }
    return out;
}

QHash<QString, qint64> ContainerEngine::parseDockerVolumeSizes(const QByteArray &json)
{
    QHash<QString, qint64> out;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    for (const QJsonValue &v : doc.object().value(QStringLiteral("Volumes")).toArray()) {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QStringLiteral("Name")).toString();
        if (!name.isEmpty()) {
            out.insert(name, parseSize(o.value(QStringLiteral("Size")).toString()));
        }
    }
    return out;
}

QList<ContainerObject> ContainerEngine::scanDocker() const
{
    bool ok = false;
    const QStringList imageIds =
        lines({QStringLiteral("images"), QStringLiteral("-aq"), QStringLiteral("--no-trunc")}, &ok);
    if (!ok) {
        return {}; // the daemon is not running, or this user may not talk to it: show nothing rather than half
    }
    QList<ContainerObject> images;
    if (!imageIds.isEmpty()) {
        images = parseDockerImages(run(QStringList{QStringLiteral("image"), QStringLiteral("inspect")} + imageIds));
    }
    QList<ContainerObject> containers;
    const QStringList containerIds = lines({QStringLiteral("ps"), QStringLiteral("-aq"), QStringLiteral("--no-trunc")});
    if (!containerIds.isEmpty()) {
        containers = parseDockerContainers(
            run(QStringList{QStringLiteral("container"), QStringLiteral("inspect"), QStringLiteral("--size")} +
                containerIds));
    }
    QHash<QString, int> uses;
    for (const ContainerObject &c : std::as_const(containers)) {
        ++uses[c.imageId];
    }
    for (ContainerObject &i : images) {
        i.usedBy = uses.value(i.id);
    }
    QList<ContainerObject> volumes;
    const QStringList volumeNames = lines({QStringLiteral("volume"), QStringLiteral("ls"), QStringLiteral("-q")});
    if (!volumeNames.isEmpty()) {
        volumes =
            parseDockerVolumes(run(QStringList{QStringLiteral("volume"), QStringLiteral("inspect")} + volumeNames));
        QHash<QString, qint64> daemonSizes;
        bool asked = false;
        for (ContainerObject &v : volumes) {
            v.size = qMax<qint64>(0, directorySize(v.mountpoint));
            if (v.size == 0) { // /var/lib/docker is root's: ask the daemon what it holds instead
                if (!asked) {
                    asked = true;
                    daemonSizes = parseDockerVolumeSizes(
                        run({QStringLiteral("system"), QStringLiteral("df"), QStringLiteral("-v"),
                             QStringLiteral("--format"), QStringLiteral("json")}));
                }
                v.size = daemonSizes.value(v.name);
            }
        }
    }
    return images + containers + volumes;
}

bool ContainerEngine::available() const
{
    return m_custom || !QStandardPaths::findExecutable(m_program).isEmpty();
}

QList<ContainerObject> ContainerEngine::scanImages() const
{
    if (isDocker()) {
        bool ok = false;
        const QStringList ids =
            lines({QStringLiteral("images"), QStringLiteral("-aq"), QStringLiteral("--no-trunc")}, &ok);
        if (!ok || ids.isEmpty()) {
            return {};
        }
        QList<ContainerObject> images =
            parseDockerImages(run(QStringList{QStringLiteral("image"), QStringLiteral("inspect")} + ids));
        // `ps` names a container's image as typed; for the cleanup list "in use" needs the id, so ask per image.
        for (ContainerObject &i : images) {
            i.usedBy = containersUsingImage(i.id).size();
        }
        return images;
    }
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
    if (isDocker()) {
        return scanDocker();
    }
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

QStringList ContainerEngine::imageNames(const QString &imageId) const
{
    const QByteArray out = run({QStringLiteral("image"), QStringLiteral("inspect"), QStringLiteral("--format"),
                                QStringLiteral("{{json .RepoTags}}"), imageId});
    QStringList names;
    for (const QJsonValue &v : QJsonDocument::fromJson(out.trimmed()).array()) {
        const QString n = v.toString();
        if (!n.isEmpty() && !n.startsWith(QLatin1String("<none>"))) {
            names << n;
        }
    }
    return names;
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

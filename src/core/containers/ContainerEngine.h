// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace Wrangler
{
// One thing a container engine keeps: an image, a container or a volume.
struct ContainerObject {
    enum Type { Image, Container, Volume };
    Type type = Image;
    QString id;             // full id; a volume's name
    QString name;           // "localhost/app:dev", a container's name, a volume's name; empty for an untagged image
    QStringList otherNames; // an image can carry several tags
    QString image;          // a container's image, as the engine names it
    QString imageId;        // a container's image id
    QString state;          // a container: running, exited...
    QString status;         // a container: "Exited (0) 5 weeks ago"
    QString project;        // the compose project it belongs to, if any
    qint64 size = 0;        // bytes it takes on its own: an image's size, a container's writable layer, a volume's data
    int usedBy = 0;         // an image: how many containers use it
    bool dangling = false;  // an untagged image
    qint64 created = 0;     // seconds since the epoch
    QString mountpoint;     // a volume's folder
};

// Asks a container engine (Podman or Docker) what it holds, through its own command line. Nothing here changes anything
// except remove(), and that only runs the engine's own rm commands without force.
class ContainerEngine
{
  public:
    // Runs `<engine> args...` and returns what it printed; `ok` says whether it exited cleanly and `errors`, when
    // given, receives what it complained about.
    using Runner = std::function<QByteArray(const QStringList &args, bool *ok, QByteArray *errors)>;

    explicit ContainerEngine(const QString &program = QStringLiteral("podman"), Runner runner = {});
    static ContainerEngine podman() { return ContainerEngine(QStringLiteral("podman")); }
    static ContainerEngine docker() { return ContainerEngine(QStringLiteral("docker")); }
    // Every engine installed on this machine (Podman, Docker), each asked separately.
    static QList<ContainerEngine> installed();

    QString program() const { return m_program; }
    QString displayName() const;
    // Docker answers differently from Podman (its listings are tables of strings, its inspect output is the detail).
    bool isDocker() const { return m_program.startsWith(QLatin1String("docker")); }
    bool available() const;
    // Everything: images, containers and volumes. Measures volume folders, so run it off the main thread.
    QList<ContainerObject> scan() const;
    // The containers that use an image, or that mount a volume (by name).
    QStringList containersUsingImage(const QString &imageId) const;
    QStringList containersUsingVolume(const QString &volume) const;
    // Every name an image carries ("busybox:1.36", "mine:1"). An image with more than one name cannot be removed by
    // its id without force, so it is removed by its names. Empty when it has none or the engine does not say.
    QStringList imageNames(const QString &imageId) const;
    QByteArray run(const QStringList &args, bool *ok = nullptr, QByteArray *errors = nullptr) const;
    // Images only: quick, for the cleanup list.
    QList<ContainerObject> scanImages() const;

    // The command that removes something, without force: "<engine> rmi <id>", "<engine> rm <id>", "<engine> volume rm
    // <name>".
    QStringList removeArgs(ContainerObject::Type type, const QStringList &ids) const;
    QString removeCommandLine(ContainerObject::Type type, const QStringList &ids) const;

    // The parsing, separate so it can be tested against what the engine prints.
    static QList<ContainerObject> parseImages(const QByteArray &json);
    static QList<ContainerObject> parseContainers(const QByteArray &json);
    static QList<ContainerObject> parseVolumes(const QByteArray &json);
    // Docker's `inspect` output (a JSON array) for images, containers and volumes. `imageUse` fills in usedBy.
    static QList<ContainerObject> parseDockerImages(const QByteArray &inspectJson);
    static QList<ContainerObject> parseDockerContainers(const QByteArray &inspectJson);
    static QList<ContainerObject> parseDockerVolumes(const QByteArray &inspectJson);
    // `docker system df -v --format json`: volume name -> bytes (the daemon's own count, for folders we cannot read).
    static QHash<QString, qint64> parseDockerVolumeSizes(const QByteArray &json);
    // "1.5GB", "512kB", "0B" as docker prints them (decimal units).
    static qint64 parseSize(const QString &text);

  private:
    QList<ContainerObject> scanDocker() const;
    QStringList lines(const QStringList &args, bool *ok = nullptr) const;
    QString m_program;
    Runner m_runner;
    bool m_custom = false; // a runner was supplied (tests): no need for the real program to exist
};
} // namespace Wrangler

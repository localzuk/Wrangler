// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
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

// Asks a container engine (Podman) what it holds, through its own command line. Nothing here changes anything except
// remove(), and that only runs the engine's own rm commands without force.
class ContainerEngine
{
  public:
    // Runs `<engine> args...` and returns what it printed; `ok` says whether it exited cleanly and `errors`, when
    // given, receives what it complained about.
    using Runner = std::function<QByteArray(const QStringList &args, bool *ok, QByteArray *errors)>;

    explicit ContainerEngine(const QString &program = QStringLiteral("podman"), Runner runner = {});
    static ContainerEngine podman() { return ContainerEngine(QStringLiteral("podman")); }

    QString program() const { return m_program; }
    QString displayName() const;
    bool available() const;
    // Everything: images, containers and volumes. Measures volume folders, so run it off the main thread.
    QList<ContainerObject> scan() const;
    // The containers that use an image, or that mount a volume (by name).
    QStringList containersUsingImage(const QString &imageId) const;
    QStringList containersUsingVolume(const QString &volume) const;
    QByteArray run(const QStringList &args, bool *ok = nullptr, QByteArray *errors = nullptr) const;
    // Images only: quick, for the cleanup list.
    QList<ContainerObject> scanImages() const;

    // The command that removes something, without force: "podman rmi <id>", "podman rm <id>", "podman volume rm
    // <name>".
    QStringList removeArgs(ContainerObject::Type type, const QStringList &ids) const;
    QString removeCommandLine(ContainerObject::Type type, const QStringList &ids) const;

    // The parsing, separate so it can be tested against what the engine prints.
    static QList<ContainerObject> parseImages(const QByteArray &json);
    static QList<ContainerObject> parseContainers(const QByteArray &json);
    static QList<ContainerObject> parseVolumes(const QByteArray &json);

  private:
    QString m_program;
    Runner m_runner;
    bool m_custom = false; // a runner was supplied (tests): no need for the real program to exist
};
} // namespace Wrangler

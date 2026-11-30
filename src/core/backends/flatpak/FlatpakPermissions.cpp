// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakPermissions.h"

#include "backends/flatpak/FlatpakOps.h"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QLibraryInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace Wrangler::FlatpakPermissions
{
namespace
{
bool validAppId(const QString &id)
{
    // Reverse-DNS names: letters, digits, underscore, dash and dots, at least two parts.
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]+(\\.[A-Za-z0-9_-]+)+$"));
    return id.size() <= 255 && re.match(id).hasMatch();
}
} // namespace

QString appIdForItem(const QString &itemId)
{
    const FlatpakRefId ref = FlatpakRefId::fromItemId(itemId);
    return (ref.kind == QLatin1String("app") && validAppId(ref.name)) ? ref.name : QString();
}

QStringList command(const QString &appId)
{
    return {QStringLiteral("kcmshell6"), QStringLiteral("kcm_flatpak"), QStringLiteral("--args"), appId};
}

bool available(const QStringList &extraPluginDirs)
{
    if (QStandardPaths::findExecutable(QStringLiteral("kcmshell6")).isEmpty() && extraPluginDirs.isEmpty()) {
        return false;
    }
    QStringList dirs = extraPluginDirs;
    for (const QString &base : QCoreApplication::libraryPaths()) {
        dirs << base + QStringLiteral("/plasma/kcms/systemsettings")
             << base + QStringLiteral("/plasma/kcms/systemsettings_qwidgets");
    }
    dirs << QLibraryInfo::path(QLibraryInfo::PluginsPath) + QStringLiteral("/plasma/kcms/systemsettings");
    for (const QString &d : std::as_const(dirs)) {
        if (QDir(d).exists() && !QDir(d).entryList({QStringLiteral("kcm_flatpak.*")}, QDir::Files).isEmpty()) {
            return true;
        }
    }
    return false;
}

bool open(const QString &appId)
{
    if (!validAppId(appId)) {
        return false;
    }
    const QStringList c = command(appId);
    return QProcess::startDetached(c.first(), c.mid(1));
}

namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("FlatpakPermissions", text);
}

// A filesystems= entry ("xdg-download/Games:ro", "~/Music", "home") in words.
struct Place {
    QString name;
    bool broad = false;
};
Place placeName(const QString &path)
{
    static const QHash<QString, const char *> xdg = {
        {QStringLiteral("xdg-desktop"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Desktop folder")},
        {QStringLiteral("xdg-documents"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Documents folder")},
        {QStringLiteral("xdg-download"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Downloads folder")},
        {QStringLiteral("xdg-music"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Music folder")},
        {QStringLiteral("xdg-pictures"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Pictures folder")},
        {QStringLiteral("xdg-public-share"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Public folder")},
        {QStringLiteral("xdg-videos"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Videos folder")},
        {QStringLiteral("xdg-templates"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Templates folder")},
        {QStringLiteral("xdg-config"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Settings of your other programs")},
        {QStringLiteral("xdg-cache"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Cache of your other programs")},
        {QStringLiteral("xdg-data"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Data of your other programs")},
        {QStringLiteral("xdg-run"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Runtime folder")},
    };
    if (path == QLatin1String("host")) {
        return {tr("All your files and the system's"), true};
    }
    if (path == QLatin1String("host-os")) {
        return {tr("The system's programs and libraries"), false};
    }
    if (path == QLatin1String("host-etc")) {
        return {tr("The system's settings (/etc)"), false};
    }
    if (path == QLatin1String("home") || path == QLatin1String("~")) {
        return {tr("Your whole home folder"), true};
    }
    const QString top = path.section(QLatin1Char('/'), 0, 0);
    const QString rest = path.section(QLatin1Char('/'), 1);
    const auto it = xdg.constFind(top);
    if (it != xdg.constEnd()) {
        const QString name = QCoreApplication::translate("FlatpakPermissions", it.value());
        // The whole of another program's settings or data is broad; one named folder in it is not.
        const bool broad = rest.isEmpty() && (top == QLatin1String("xdg-config") || top == QLatin1String("xdg-data"));
        return {rest.isEmpty() ? name : tr("%1: %2").arg(name, rest), broad};
    }
    if (path.startsWith(QLatin1String("~/"))) {
        return {tr("The folder %1 in your home").arg(path.mid(2)), false};
    }
    return {tr("The folder %1").arg(path), path == QLatin1String("/")};
}

// A D-Bus name, in words where it is a well-known one.
QString serviceName(const QString &name)
{
    static const QHash<QString, const char *> known = {
        {QStringLiteral("org.freedesktop.secrets"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Your saved passwords")},
        {QStringLiteral("org.kde.kwalletd5"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Your saved passwords")},
        {QStringLiteral("org.kde.kwalletd6"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Your saved passwords")},
        {QStringLiteral("org.freedesktop.Notifications"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Notifications")},
        {QStringLiteral("org.kde.StatusNotifierWatcher"), QT_TRANSLATE_NOOP("FlatpakPermissions", "System tray icon")},
        {QStringLiteral("org.freedesktop.NetworkManager"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Network settings")},
        {QStringLiteral("org.freedesktop.UPower"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Battery status")},
        {QStringLiteral("org.freedesktop.login1"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Login sessions")},
        {QStringLiteral("org.freedesktop.ScreenSaver"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Screen saver")},
        {QStringLiteral("org.bluez"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Bluetooth")},
        {QStringLiteral("org.freedesktop.Avahi"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Local network discovery")},
        {QStringLiteral("org.freedesktop.UDisks2"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Disks and drives")},
    };
    if (name.startsWith(QLatin1String("org.mpris.MediaPlayer2."))) {
        return tr("Media controls"); // a player announcing itself to the panel's media controls
    }
    const auto it = known.constFind(name);
    return it == known.constEnd() ? name : QCoreApplication::translate("FlatpakPermissions", it.value());
}
} // namespace

QString groupName(const QString &group)
{
    static const QHash<QString, const char *> names = {
        {QStringLiteral("network"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Network")},
        {QStringLiteral("files"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Files")},
        {QStringLiteral("devices"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Devices")},
        {QStringLiteral("display"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Display")},
        {QStringLiteral("sound"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Sound")},
        {QStringLiteral("services"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Other programs and services")},
        {QStringLiteral("features"), QT_TRANSLATE_NOOP("FlatpakPermissions", "Other")},
    };
    const auto it = names.constFind(group);
    return it == names.constEnd() ? group : QCoreApplication::translate("FlatpakPermissions", it.value());
}

QList<Entry> describe(const QString &metadata)
{
    QHash<QString, QHash<QString, QStringList>> sections; // [section] -> key -> values
    QString section;
    for (const QString &line : metadata.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']'))) {
            section = t.mid(1, t.size() - 2);
        } else if (!section.isEmpty() && t.contains(QLatin1Char('=')) && !t.startsWith(QLatin1Char('#'))) {
            sections[section][t.section(QLatin1Char('='), 0, 0).trimmed()] =
                t.section(QLatin1Char('='), 1).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        }
    }
    const QHash<QString, QStringList> ctx = sections.value(QStringLiteral("Context"));
    // Overrides can take something away again with "!", in order: what is left is what counts. A filesystem keeps
    // its ":ro" / ":create" suffix, and "!home" takes away "home" whatever its suffix.
    auto list = [&ctx](const char *key) {
        QStringList out;
        for (const QString &v : ctx.value(QString::fromLatin1(key))) {
            if (v.startsWith(QLatin1Char('!'))) {
                const QString gone = v.mid(1).section(QLatin1Char(':'), 0, 0);
                out.removeIf([&gone](const QString &x) { return x.section(QLatin1Char(':'), 0, 0) == gone; });
            } else {
                out << v;
            }
        }
        return out;
    };
    const QStringList shared = list("shared"), sockets = list("sockets"), devices = list("devices"),
                      features = list("features"), fs = list("filesystems");
    QList<Entry> out;
    if (shared.contains(QLatin1String("network"))) {
        out.append({QStringLiteral("network"), QStringLiteral("network-connect"), tr("Internet and local network"),
                    tr("It can connect to other computers and download or send data."), false});
    }
    for (const QString &raw : fs) {
        QString path = raw;
        QString mode;
        if (path.contains(QLatin1Char(':'))) {
            mode = path.section(QLatin1Char(':'), -1);
            path = path.section(QLatin1Char(':'), 0, -2);
        }
        const Place p = placeName(path);
        const QString how = mode == QLatin1String("ro")       ? tr("Read only")
                            : mode == QLatin1String("create") ? tr("Read and write, and it may create the folder")
                                                              : tr("Read and write");
        out.append({QStringLiteral("files"), p.broad ? QStringLiteral("drive-harddisk") : QStringLiteral("folder"),
                    p.name, how, p.broad && mode != QLatin1String("ro")});
    }
    if (devices.contains(QLatin1String("all"))) {
        out.append({QStringLiteral("devices"), QStringLiteral("computer"), tr("All devices"),
                    tr("Cameras, microphones, game controllers, USB devices and anything else plugged in."), true});
    } else {
        if (devices.contains(QLatin1String("dri"))) {
            out.append({QStringLiteral("devices"), QStringLiteral("show-gpu-effects"), tr("Graphics acceleration"),
                        tr("Uses the graphics card directly, for speed."), false});
        }
        if (devices.contains(QLatin1String("input"))) {
            out.append({QStringLiteral("devices"), QStringLiteral("input-gamepad"), tr("Input devices"),
                        tr("Game controllers and other input devices."), false});
        }
        if (devices.contains(QLatin1String("usb"))) {
            out.append({QStringLiteral("devices"), QStringLiteral("drive-removable-media"), tr("USB devices"),
                        tr("Devices plugged in over USB."), false});
        }
        if (devices.contains(QLatin1String("kvm"))) {
            out.append({QStringLiteral("devices"), QStringLiteral("computer"), tr("Virtual machines"),
                        tr("Hardware acceleration for running virtual machines."), false});
        }
    }
    if (sockets.contains(QLatin1String("x11")) && !sockets.contains(QLatin1String("fallback-x11"))) {
        out.append({QStringLiteral("display"), QStringLiteral("preferences-desktop-display"),
                    tr("X11 windowing system"),
                    tr("Other X11 programs can see its windows and what you type, and it can see theirs."), true});
    } else if (sockets.contains(QLatin1String("wayland")) || sockets.contains(QLatin1String("fallback-x11"))) {
        out.append({QStringLiteral("display"), QStringLiteral("preferences-desktop-display"), tr("Shows windows"),
                    sockets.contains(QLatin1String("wayland"))
                        ? tr("Through Wayland, which keeps programs' windows apart.")
                        : tr("Through X11 only when Wayland is not available."),
                    false});
    }
    if (sockets.contains(QLatin1String("pulseaudio"))) {
        out.append({QStringLiteral("sound"), QStringLiteral("audio-volume-high"), tr("Sound and microphone"),
                    tr("It can play sound, and record from microphones."), false});
    }
    if (sockets.contains(QLatin1String("cups"))) {
        out.append({QStringLiteral("devices"), QStringLiteral("printer"), tr("Printers"),
                    tr("It can print directly, without asking first."), false});
    }
    if (sockets.contains(QLatin1String("pcsc"))) {
        out.append({QStringLiteral("devices"), QStringLiteral("object-locked"), tr("Smart cards"),
                    tr("Smart card readers and security keys."), false});
    }
    if (sockets.contains(QLatin1String("ssh-auth"))) {
        out.append({QStringLiteral("services"), QStringLiteral("dialog-password"), tr("Your SSH keys"),
                    tr("It can log in to other computers as you, through the SSH agent."), false});
    }
    if (sockets.contains(QLatin1String("gpg-agent"))) {
        out.append({QStringLiteral("services"), QStringLiteral("dialog-password"), tr("Your GPG keys"),
                    tr("It can sign and decrypt with your keys, through the GPG agent."), false});
    }
    if (sockets.contains(QLatin1String("session-bus"))) {
        out.append({QStringLiteral("services"), QStringLiteral("applications-system"),
                    tr("Every program in your session"),
                    tr("Full access to the session bus: it can talk to and control your other programs."), true});
    }
    if (sockets.contains(QLatin1String("system-bus"))) {
        out.append({QStringLiteral("services"), QStringLiteral("applications-system"), tr("Every system service"),
                    tr("Full access to the system bus."), true});
    }
    // Named services. Running programs outside the sandbox is the one that matters most.
    QStringList talks, systemTalks;
    const QHash<QString, QStringList> session = sections.value(QStringLiteral("Session Bus Policy"));
    for (auto it = session.cbegin(); it != session.cend(); ++it) {
        const QString how = it.value().value(0);
        if (how != QLatin1String("talk") && how != QLatin1String("own")) {
            continue;
        }
        if (it.key() == QLatin1String("org.freedesktop.Flatpak")) {
            out.append(
                {QStringLiteral("services"), QStringLiteral("dialog-warning"), tr("Run programs outside its sandbox"),
                 tr("It can start commands on your system with your access, so the sandbox does not hold it."), true});
        } else if (!it.key().startsWith(QLatin1String("org.freedesktop.portal."))) {
            talks << serviceName(it.key());
        }
    }
    const QHash<QString, QStringList> system = sections.value(QStringLiteral("System Bus Policy"));
    for (auto it = system.cbegin(); it != system.cend(); ++it) {
        const QString how = it.value().value(0);
        if (how == QLatin1String("talk") || how == QLatin1String("own")) {
            systemTalks << serviceName(it.key());
        }
    }
    talks.removeDuplicates();
    talks.sort(Qt::CaseInsensitive);
    systemTalks.removeDuplicates();
    systemTalks.sort(Qt::CaseInsensitive);
    if (!talks.isEmpty()) {
        out.append({QStringLiteral("services"), QStringLiteral("applications-system"), tr("Talks to other programs"),
                    talks.join(QStringLiteral(", ")), false});
    }
    if (!systemTalks.isEmpty()) {
        out.append({QStringLiteral("services"), QStringLiteral("applications-system"), tr("Talks to system services"),
                    systemTalks.join(QStringLiteral(", ")), false});
    }
    if (features.contains(QLatin1String("bluetooth"))) {
        out.append({QStringLiteral("features"), QStringLiteral("preferences-system-bluetooth"), tr("Bluetooth"),
                    tr("It can use Bluetooth directly."), false});
    }
    if (features.contains(QLatin1String("devel"))) {
        out.append({QStringLiteral("features"), QStringLiteral("applications-development"), tr("Debugging"),
                    tr("Developer features that let it inspect other processes in its sandbox."), false});
    }
    if (features.contains(QLatin1String("multiarch"))) {
        out.append({QStringLiteral("features"), QStringLiteral("system-run"), tr("32-bit programs"),
                    tr("It can run programs built for older 32-bit systems."), false});
    }
    return out;
}

QVariantList toVariant(const QList<Entry> &entries)
{
    QVariantList out;
    for (const Entry &e : entries) {
        out.append(QVariantMap{{QStringLiteral("group"), e.group},
                               {QStringLiteral("groupName"), groupName(e.group)},
                               {QStringLiteral("icon"), e.icon},
                               {QStringLiteral("title"), e.title},
                               {QStringLiteral("detail"), e.detail},
                               {QStringLiteral("broad"), e.broad}});
    }
    return out;
}

QString installedPermissions(const QString &itemId)
{
    const FlatpakRefId ref = FlatpakRefId::fromItemId(itemId);
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    if (ref.kind != QLatin1String("app") || !validAppId(ref.name) || !plain.match(ref.installation).hasMatch() ||
        !plain.match(ref.arch).hasMatch() || !plain.match(ref.branch).hasMatch() ||
        QStandardPaths::findExecutable(QStringLiteral("flatpak")).isEmpty()) {
        return {};
    }
    const QString scope = ref.installation == QLatin1String("user") ? QStringLiteral("--user")
                          : ref.installation == QLatin1String("system")
                              ? QStringLiteral("--system")
                              : QStringLiteral("--installation=") + ref.installation;
    QProcess p;
    p.start(QStringLiteral("flatpak"),
            {QStringLiteral("info"), scope, QStringLiteral("--show-permissions"), ref.full()});
    if (!p.waitForFinished(10000) || p.exitCode() != 0) {
        p.kill();
        return {};
    }
    return QString::fromUtf8(p.readAllStandardOutput());
}
} // namespace Wrangler::FlatpakPermissions

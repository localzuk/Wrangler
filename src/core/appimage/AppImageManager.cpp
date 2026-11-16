// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImageManager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

namespace Wrangler
{
namespace
{
constexpr auto ManagedKey = "X-Wrangler-Managed";
constexpr auto PathKey = "X-Wrangler-AppImage-Path";

QString sha256Of(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

QString guessName(const QString &file)
{
    QString n = QFileInfo(file).completeBaseName();
    static const QRegularExpression tail(QStringLiteral("[-_.](x86_64|x64|amd64|linux|latest|\\d.*)$"),
                                         QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < 4; ++i) {
        const QString t = QString(n).remove(tail);
        if (t == n || t.isEmpty()) {
            break;
        }
        n = t;
    }
    return n;
}

QString normalised(const QString &s)
{
    QString n = s.toLower();
    n.remove(QRegularExpression(QStringLiteral("[\\s\\-_.]")));
    return n;
}

qint64 dirSize(const QString &path)
{
    qint64 sum = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        sum += it.fileInfo().size();
    }
    return sum;
}

QFile::Permissions executablePerms()
{
    return QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup | QFile::ExeGroup |
           QFile::ReadOther | QFile::ExeOther;
}

// Value of `key` in the [Desktop Entry] group of a desktop file, unlocalised.
QString desktopValue(const QString &file, const QByteArray &key)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    bool inEntry = false;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.startsWith('[')) {
            inEntry = line == "[Desktop Entry]";
        } else if (inEntry && line.startsWith(QByteArray(key + '='))) {
            return QString::fromUtf8(line.mid(key.size() + 1));
        }
    }
    return {};
}

// Desktop-entry string escapes (\s \n \t \r \\), undone in one pass so "\\n" stays a backslash and an n.
QString unescapeDesktop(const QString &v)
{
    QString out;
    out.reserve(v.size());
    for (qsizetype i = 0; i < v.size(); ++i) {
        if (v.at(i) != QLatin1Char('\\') || i + 1 >= v.size()) {
            out += v.at(i);
            continue;
        }
        const QChar n = v.at(++i);
        if (n == QLatin1Char('s')) {
            out += QLatin1Char(' ');
        } else if (n == QLatin1Char('n')) {
            out += QLatin1Char('\n');
        } else if (n == QLatin1Char('t')) {
            out += QLatin1Char('\t');
        } else if (n == QLatin1Char('r')) {
            out += QLatin1Char('\r');
        } else if (n == QLatin1Char('\\')) {
            out += QLatin1Char('\\');
        } else {
            out += QLatin1Char('\\');
            out += n;
        }
    }
    return out;
}

// A file path as a desktop-entry string value: one line, whatever the file is called.
QString escapeDesktop(QString v)
{
    v.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
    v.replace(QLatin1Char('\n'), QLatin1String("\\n"));
    v.replace(QLatin1Char('\r'), QLatin1String("\\r"));
    v.replace(QLatin1Char('\t'), QLatin1String("\\t"));
    return v;
}

// A value read from another desktop file (already escaped): only make sure it cannot start a new line.
QString singleLine(QString v)
{
    v.replace(QLatin1Char('\n'), QLatin1Char(' '));
    v.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return v;
}

QString homeConfigGroup(const QString &id)
{
    return QStringLiteral("AppImage/") + id;
}
} // namespace

AppImageManager::AppImageManager(const AppImagePaths &paths) : m_paths(paths) {}

QString AppImageManager::slug(const QString &name)
{
    QString s = name.toLower();
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    while (s.startsWith(QLatin1Char('-'))) {
        s.remove(0, 1);
    }
    while (s.endsWith(QLatin1Char('-'))) {
        s.chop(1);
    }
    return s.isEmpty() ? QStringLiteral("app") : s;
}

QString AppImageManager::execQuote(const QString &arg)
{
    static const QRegularExpression special(QStringLiteral("[\\s\"'\\\\<>~|&;$*?#()`]"));
    QString q = arg;
    if (arg.isEmpty() || arg.contains(special)) {
        // Exec reserved characters inside double quotes are escaped with a backslash; the .desktop string
        // layer then needs every backslash doubled, and control characters written as escapes.
        q.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
        q.replace(QLatin1Char('"'), QLatin1String("\\\""));
        q.replace(QLatin1Char('`'), QLatin1String("\\`"));
        q.replace(QLatin1Char('$'), QLatin1String("\\$"));
        q = QLatin1Char('"') + escapeDesktop(q) + QLatin1Char('"');
    }
    // A literal percent sign would otherwise be read as a field code (%f, %U...), quoted or not.
    q.replace(QLatin1Char('%'), QLatin1String("%%"));
    return q;
}

QString AppImageManager::idFor(const QString &path) const
{
    const QString existing = state(path).id;
    if (!existing.isEmpty()) {
        return existing;
    }
    const AppImageInfo info = readAppImageInfo(path, false);
    return uniqueId(QFileInfo(path).absoluteFilePath(),
                    info.desktop.name.isEmpty() ? guessName(path) : info.desktop.name);
}

bool AppImageManager::idTakenByOther(const QString &id, const QString &absPath) const
{
    // Launchers of another AppImage use this id.
    for (const QString &f : managedFilesFor(id)) {
        const QString owner = unescapeDesktop(desktopValue(f, PathKey));
        if (!owner.isEmpty() && owner != absPath) {
            return true;
        }
    }
    // Or its settings do (saved before it had launchers, or kept by an update).
    QSettings cfg(m_paths.configFile, QSettings::IniFormat);
    cfg.beginGroup(homeConfigGroup(id));
    for (const char *key : {"path", "installedPath"}) {
        const QString owner = cfg.value(QLatin1String(key)).toString();
        if (!owner.isEmpty() && owner != absPath && QFileInfo::exists(owner)) {
            return true;
        }
    }
    return false;
}

QString AppImageManager::uniqueId(const QString &absPath, const QString &name) const
{
    const QString base = slug(name);
    QString id = base;
    for (int i = 2; i < 1000 && idTakenByOther(id, absPath); ++i) {
        id = QStringLiteral("%1-%2").arg(base).arg(i);
    }
    return id;
}

bool AppImageManager::discard(const QString &path) const
{
    const QFileInfo fi(path);
    if (!fi.exists() && !fi.isSymLink()) {
        return true;
    }
    if (m_paths.useTrash) {
        QString out;
        return QFile::moveToTrash(path, &out);
    }
    return fi.isDir() && !fi.isSymLink() ? QDir(path).removeRecursively() : QFile::remove(path);
}

QString AppImageManager::uniqueName(const QString &dir, const QString &name) const
{
    if (!QFileInfo::exists(dir + QLatin1Char('/') + name)) {
        return name;
    }
    const QFileInfo fi(name);
    const QString base = fi.completeBaseName();
    const QString suffix = fi.suffix().isEmpty() ? QString() : QLatin1Char('.') + fi.suffix();
    for (int i = 2; i < 1000; ++i) {
        const QString candidate = QStringLiteral("%1-%2%3").arg(base).arg(i).arg(suffix);
        if (!QFileInfo::exists(dir + QLatin1Char('/') + candidate)) {
            return candidate;
        }
    }
    return name;
}

// ---------------------------------------------------------------- import

QString AppImageManager::identicalInLibrary(const QString &path) const
{
    const qint64 size = QFileInfo(path).size();
    const QString canonical = QFileInfo(path).canonicalFilePath();
    QString hash;
    QStringList candidates;
    const QDir lib(m_paths.library);
    for (const QFileInfo &fi : lib.entryInfoList(QDir::Files)) {
        candidates << fi.absoluteFilePath();
    }
    for (const QFileInfo &d : lib.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (d.fileName().startsWith(QLatin1Char('.'))) {
            continue; // our own bookkeeping folders
        }
        for (const QFileInfo &fi : QDir(d.absoluteFilePath()).entryInfoList(QDir::Files)) {
            candidates << fi.absoluteFilePath();
        }
    }
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c).canonicalFilePath() == canonical || QFileInfo(c).size() != size ||
            !c.endsWith(QLatin1String(".appimage"), Qt::CaseInsensitive)) {
            continue;
        }
        if (hash.isEmpty()) {
            hash = sha256Of(path);
        }
        if (sha256Of(c) == hash) {
            return c;
        }
    }
    return {};
}

ImportResult AppImageManager::importFile(const QString &source, bool move) const
{
    ImportResult r;
    const QFileInfo src(source);
    if (!src.isFile()) {
        r.error = QStringLiteral("%1 is not a file").arg(source);
        return r;
    }
    if (!isAppImage(source)) {
        r.error = QStringLiteral("%1 is not an AppImage").arg(src.fileName());
        return r;
    }
    if (!QDir().mkpath(m_paths.library)) {
        r.error = QStringLiteral("Could not create %1").arg(m_paths.library);
        return r;
    }
    if (src.canonicalPath() == QFileInfo(m_paths.library).canonicalFilePath()) {
        QFile::setPermissions(source, QFile::permissions(source) | executablePerms());
        r.status = ImportResult::AlreadyInLibrary;
        r.path = src.canonicalFilePath();
        return r;
    }
    const QString twin = identicalInLibrary(source);
    if (!twin.isEmpty()) {
        r.status = ImportResult::AlreadyInLibrary;
        r.path = twin;
        return r;
    }

    const QString dest = m_paths.library + QLatin1Char('/') + uniqueName(m_paths.library, src.fileName());
    bool ok = false;
    if (move && QFile::rename(source, dest)) {
        ok = true;
    } else {
        // Different filesystem (or copy mode): copy, verify, and only then remove the original.
        ok = QFile::copy(source, dest);
        if (ok && QFileInfo(dest).size() != src.size()) {
            QFile::remove(dest);
            ok = false;
        }
        if (ok && move && !QFile::remove(source)) {
            // Imported, but the original could not be removed: not an error for the user, the copy is valid.
        }
    }
    if (!ok) {
        r.error = QStringLiteral("Could not move %1 into %2").arg(src.fileName(), m_paths.library);
        return r;
    }
    QFile::setPermissions(dest, QFile::permissions(dest) | executablePerms());
    r.status = ImportResult::Imported;
    r.path = dest;
    return r;
}

// ---------------------------------------------------------------- library location

namespace
{
bool sameOrInside(const QString &child, const QString &parent)
{
    const QString c = QDir::cleanPath(child), p = QDir::cleanPath(parent);
    return c == p || c.startsWith(p + QLatin1Char('/'));
}
// Move by rename, or copy-verify-remove across volumes. The original is only removed once the copy is complete.
bool moveFile(const QString &from, const QString &to)
{
    if (QFile::rename(from, to)) {
        return true;
    }
    if (!QFile::copy(from, to)) {
        QFile::remove(to);
        return false;
    }
    if (QFileInfo(to).size() != QFileInfo(from).size()) {
        QFile::remove(to);
        return false;
    }
    QFile::setPermissions(to, QFile::permissions(from) | executablePerms());
    return QFile::remove(from);
}
} // namespace

LibraryMovePlan AppImageManager::planLibraryMove(const QString &newLibrary) const
{
    LibraryMovePlan plan;
    if (newLibrary.isEmpty() || !QDir::isAbsolutePath(newLibrary)) {
        plan.error = QStringLiteral("Choose a folder by its full path");
        return plan;
    }
    plan.folder = QDir::cleanPath(newLibrary);
    const QString current = QDir::cleanPath(m_paths.library);
    if (plan.folder == current) {
        plan.error = QStringLiteral("That is already your AppImage folder");
        return plan;
    }
    // The hidden working folders belong to the current library; the new one must not be inside them.
    if (sameOrInside(plan.folder, m_paths.previousDir()) || sameOrInside(plan.folder, m_paths.updateDir())) {
        plan.error = QStringLiteral("That folder is used by Wrangler to keep old versions; pick another one");
        return plan;
    }
    const QFileInfo fi(plan.folder);
    if (fi.exists() && !fi.isDir()) {
        plan.error = QStringLiteral("%1 is a file, not a folder").arg(plan.folder);
        return plan;
    }
    // Writable: the folder itself, or the nearest folder above it that exists (it will be created).
    QString probe = plan.folder;
    while (!QFileInfo::exists(probe) && probe != QLatin1String("/")) {
        probe = QFileInfo(probe).absolutePath();
    }
    if (!QFileInfo(probe).isWritable()) {
        plan.error = QStringLiteral("You cannot write to %1").arg(probe);
        return plan;
    }
    const QDir old(current);
    for (const QString &f : old.entryList(QDir::Files, QDir::Name)) {
        const QString full = old.filePath(f);
        if (!isAppImage(full)) {
            continue;
        }
        plan.files << f;
        plan.bytes += QFileInfo(full).size();
        if (QFileInfo::exists(plan.folder + QLatin1Char('/') + f)) {
            plan.clashes << f;
        }
    }
    if (fi.exists() && !plan.files.isEmpty()) {
        // Same volume if the filesystems match; otherwise every byte is copied.
        plan.sameVolume = QStorageInfo(plan.folder).device() == QStorageInfo(current).device();
    } else if (!plan.files.isEmpty()) {
        plan.sameVolume = QStorageInfo(probe).device() == QStorageInfo(current).device();
    }
    plan.ok = true;
    return plan;
}

OpResult AppImageManager::changeLibrary(const QString &newLibrary, bool moveExisting,
                                        const std::function<void(int, int, const QString &)> &progress) const
{
    OpResult r;
    const LibraryMovePlan plan = planLibraryMove(newLibrary);
    if (!plan.ok) {
        r.message = plan.error;
        return r;
    }
    if (!QDir().mkpath(plan.folder)) {
        r.message = QStringLiteral("Could not create %1").arg(plan.folder);
        return r;
    }
    const QString oldLib = QDir::cleanPath(m_paths.library);
    QStringList extras = AppImagePaths::savedExtraFolders(m_paths.configFile);
    QStringList failed;
    int moved = 0;

    if (moveExisting) {
        int done = 0;
        for (const QString &name : plan.files) {
            if (progress) {
                progress(done, int(plan.files.size()), name);
            }
            ++done;
            const QString from = oldLib + QLatin1Char('/') + name;
            // Look the id up before the file moves; launchers are found by the path they name.
            const QString id = idFor(from);
            const QString to = plan.folder + QLatin1Char('/') + uniqueName(plan.folder, name);
            if (!moveFile(from, to)) {
                failed << name;
                continue;
            }
            QFile::setPermissions(to, QFile::permissions(to) | executablePerms());
            ++moved;
            {
                QSettings cfg(m_paths.configFile, QSettings::IniFormat);
                cfg.beginGroup(homeConfigGroup(id));
                for (const QString &key : {QStringLiteral("installedPath"), QStringLiteral("path")}) {
                    if (cfg.contains(key)) {
                        cfg.setValue(key, to);
                    }
                }
                // The kept previous version travels with it, so rollback keeps working.
                const QString prev = cfg.value(QStringLiteral("previous")).toString();
                if (!prev.isEmpty() && QFileInfo::exists(prev) && sameOrInside(prev, m_paths.previousDir())) {
                    const QString newPrevDir = plan.folder + QStringLiteral("/.wrangler-previous");
                    QDir().mkpath(newPrevDir);
                    const QString newPrev = newPrevDir + QLatin1Char('/') + QFileInfo(prev).fileName();
                    if (moveFile(prev, newPrev)) {
                        cfg.setValue(QStringLiteral("previous"), newPrev);
                        const QString orig = cfg.value(QStringLiteral("previousOriginal")).toString();
                        if (orig == from) {
                            cfg.setValue(QStringLiteral("previousOriginal"), to);
                        } else if (sameOrInside(orig, oldLib)) {
                            cfg.setValue(QStringLiteral("previousOriginal"),
                                         QString(plan.folder + orig.mid(oldLib.size())));
                        }
                    }
                }
            }
            repoint(id, from, to);
        }
        if (progress) {
            progress(int(plan.files.size()), int(plan.files.size()), QString());
        }
        refreshMenu();
    }
    // Whatever stays behind (declined, or failed) is still found, and offered for moving.
    if (!moveExisting || !failed.isEmpty()) {
        extras << oldLib;
    }
    extras.removeAll(plan.folder);
    if (!AppImagePaths::saveLibrary(m_paths.configFile, plan.folder, extras)) {
        r.message =
            QStringLiteral("The AppImages were handled, but the new folder could not be saved in your settings");
        r.details = failed;
        return r;
    }
    r.ok = failed.isEmpty();
    r.path = plan.folder;
    r.details = failed;
    if (!failed.isEmpty()) {
        r.message =
            QStringLiteral(
                "Your AppImage folder is now %1. %2 of %3 AppImages moved; %4 could not be moved and stay in %5.")
                .arg(plan.folder)
                .arg(moved)
                .arg(plan.files.size())
                .arg(failed.size())
                .arg(oldLib);
        r.ok = true; // the folder did change; the leftovers are reported
    } else if (moveExisting) {
        r.message = QStringLiteral("Your AppImage folder is now %1. %2 AppImages moved.").arg(plan.folder).arg(moved);
    } else {
        r.message =
            QStringLiteral("Your AppImage folder is now %1. Existing AppImages stay in %2 and can be moved later.")
                .arg(plan.folder, oldLib);
    }
    return r;
}

// ---------------------------------------------------------------- launchers

QString AppImageManager::installIcon(const QString &id, const AppImageInfo &info) const
{
    const QString name = QStringLiteral("wrangler-appimage-") + id;
    if (info.iconData.isEmpty()) {
        return QStringLiteral("application-x-executable");
    }
    QString dir;
    QString suffix = info.iconSuffix;
    if (suffix == QLatin1String("svg")) {
        dir = m_paths.icons + QStringLiteral("/scalable/apps");
    } else {
        QImage img;
        img.loadFromData(info.iconData);
        suffix = QStringLiteral("png");
        const int side = img.isNull() ? 256 : std::max(img.width(), img.height());
        dir = m_paths.icons + QStringLiteral("/%1x%1/apps").arg(side);
    }
    QDir().mkpath(dir);
    QSaveFile f(dir + QLatin1Char('/') + name + QLatin1Char('.') + suffix);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(info.iconData);
        f.commit();
    }
    return name;
}

void AppImageManager::removeIcons(const QString &id) const
{
    const QString name = QStringLiteral("wrangler-appimage-") + id;
    QDirIterator it(m_paths.icons, {name + QStringLiteral(".*")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        discard(it.next());
    }
}

AppImageManager::Prepared AppImageManager::prepare(const QString &path) const
{
    Prepared p;
    if (!QFileInfo(path).isFile()) {
        return p;
    }
    if (!QFileInfo(path).isExecutable()) {
        QFile::setPermissions(path, QFile::permissions(path) | executablePerms());
    }
    const AppImageInfo info = readAppImageInfo(path, true);
    p.data.name = info.desktop.name.isEmpty() ? guessName(path) : info.desktop.name;
    p.data.comment = info.desktop.comment;
    p.data.categories = info.desktop.categories.isEmpty()
                            ? QStringLiteral("Utility;")
                            : info.desktop.categories.join(QLatin1Char(';')) + QLatin1Char(';');
    p.data.terminal = info.desktop.terminal;
    p.data.version = info.desktop.appImageVersion;
    const QString existing = state(path).id;
    p.id = existing.isEmpty() ? uniqueId(QFileInfo(path).absoluteFilePath(), p.data.name) : existing;
    p.data.icon = installIcon(p.id, info);
    p.ok = true;
    return p;
}

QString AppImageManager::buildLauncher(const QString &path, const QString &id, const LauncherData &d,
                                       const AppSettings &s, bool autostart) const
{
    Q_UNUSED(id)
    QStringList exec;
    if (s.firejail && !QStandardPaths::findExecutable(QStringLiteral("firejail")).isEmpty()) {
        exec << QStringLiteral("firejail") << QStringLiteral("--appimage");
    }
    if (!s.env.isEmpty()) {
        exec << QStringLiteral("env");
        for (const QString &e : s.env) {
            exec << execQuote(e);
        }
    }
    exec << execQuote(path);
    if (!s.args.trimmed().isEmpty()) {
        exec << singleLine(s.args.trimmed()); // the user writes this in Exec syntax already
    }
    if (!autostart) {
        exec << QStringLiteral("%U");
    }
    QString out;
    out += QStringLiteral("[Desktop Entry]\nType=Application\n");
    // Every value stays on its own line: names come from inside the AppImage and paths from its file name.
    out += QStringLiteral("Name=%1\n").arg(singleLine(d.name));
    if (!d.comment.isEmpty()) {
        out += QStringLiteral("Comment=%1\n").arg(singleLine(d.comment));
    }
    out += QStringLiteral("Exec=%1\n").arg(exec.join(QLatin1Char(' ')));
    out += QStringLiteral("TryExec=%1\n").arg(escapeDesktop(path));
    out += QStringLiteral("Icon=%1\n").arg(singleLine(d.icon));
    out += QStringLiteral("Terminal=%1\n").arg(d.terminal ? QStringLiteral("true") : QStringLiteral("false"));
    out += QStringLiteral("Categories=%1\n").arg(singleLine(d.categories));
    if (!d.version.isEmpty()) {
        out += QStringLiteral("X-AppImage-Version=%1\n").arg(singleLine(d.version));
    }
    out +=
        QStringLiteral("%1=true\n%2=%3\n").arg(QLatin1String(ManagedKey), QLatin1String(PathKey), escapeDesktop(path));
    if (autostart) {
        out += QStringLiteral("X-GNOME-Autostart-enabled=true\n");
    }
    return out;
}

bool AppImageManager::writeLauncher(const QString &file, const QString &content, bool executable) const
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly) || f.write(content.toUtf8()) < 0 || !f.commit()) {
        return false;
    }
    QFile::setPermissions(file, executable
                                    ? executablePerms()
                                    : (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther));
    return true;
}

AppImageManager::LauncherData AppImageManager::readLauncher(const QString &file) const
{
    LauncherData d;
    d.name = desktopValue(file, "Name");
    d.comment = desktopValue(file, "Comment");
    d.categories = desktopValue(file, "Categories");
    d.icon = desktopValue(file, "Icon");
    d.version = desktopValue(file, "X-AppImage-Version");
    d.terminal = desktopValue(file, "Terminal") == QLatin1String("true");
    return d;
}

QString AppImageManager::findManaged(const QString &dir, const QString &path) const
{
    const QDir d(dir);
    const QString wanted = QFileInfo(path).absoluteFilePath();
    for (const QString &f : d.entryList({QStringLiteral("wrangler-appimage-*.desktop")}, QDir::Files)) {
        const QString full = d.filePath(f);
        if (unescapeDesktop(desktopValue(full, PathKey)) == wanted) {
            return full;
        }
    }
    return {};
}

IntegrationState AppImageManager::state(const QString &path) const
{
    IntegrationState s;
    s.executable = QFileInfo(path).isExecutable();
    const QString abs = QFileInfo(path).absoluteFilePath();
    const QString menu = findManaged(m_paths.applications, abs);
    const QString shortcut = findManaged(m_paths.desktop, abs);
    const QString autostart = findManaged(m_paths.autostart, abs);
    s.inMenu = !menu.isEmpty();
    s.hasShortcut = !shortcut.isEmpty();
    s.autostart = !autostart.isEmpty();
    const QString any = !menu.isEmpty() ? menu : (!shortcut.isEmpty() ? shortcut : autostart);
    if (!any.isEmpty()) {
        QString id = QFileInfo(any).completeBaseName();
        id.remove(QStringLiteral("wrangler-appimage-"));
        s.id = id;
    }
    return s;
}

AppSettings AppImageManager::settings(const QString &path) const
{
    AppSettings out;
    const QString id = idFor(path);
    QSettings cfg(m_paths.configFile, QSettings::IniFormat);
    cfg.beginGroup(homeConfigGroup(id));
    out.args = cfg.value(QStringLiteral("args")).toString();
    out.env = cfg.value(QStringLiteral("env")).toStringList();
    out.firejail = cfg.value(QStringLiteral("firejail")).toBool();
    return out;
}

OpResult AppImageManager::writeAll(const QString &path, const QString &id) const
{
    // Rewrites every launcher that currently exists for `path` with the stored settings.
    OpResult r;
    r.ok = true;
    const QString abs = QFileInfo(path).absoluteFilePath();
    AppSettings s;
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        s.args = cfg.value(QStringLiteral("args")).toString();
        s.env = cfg.value(QStringLiteral("env")).toStringList();
        s.firejail = cfg.value(QStringLiteral("firejail")).toBool();
    }
    struct Target {
        QString dir;
        bool autostart;
        bool executable;
    };
    for (const Target &t : {Target{m_paths.applications, false, false}, Target{m_paths.desktop, false, true},
                            Target{m_paths.autostart, true, false}}) {
        const QString file = t.dir + QLatin1Char('/') + launcherFileName(id);
        const QString existing = QFileInfo::exists(file) ? file : findManaged(t.dir, abs);
        if (existing.isEmpty()) {
            continue;
        }
        const LauncherData d = readLauncher(existing);
        if (!writeLauncher(existing, buildLauncher(abs, id, d, s, t.autostart), t.executable)) {
            r.ok = false;
            r.message = QStringLiteral("Could not write %1").arg(existing);
            return r;
        }
        r.details << existing;
    }
    return r;
}

OpResult AppImageManager::setSettings(const QString &path, const AppSettings &s) const
{
    const QString id = idFor(path);
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        cfg.setValue(QStringLiteral("path"), QFileInfo(path).absoluteFilePath()); // claims the id
        cfg.setValue(QStringLiteral("args"), s.args);
        cfg.setValue(QStringLiteral("env"), s.env);
        cfg.setValue(QStringLiteral("firejail"), s.firejail);
    }
    OpResult r = writeAll(path, id);
    if (r.ok) {
        r.message = r.details.isEmpty() ? QStringLiteral("Saved; applies when it is added to the menu")
                                        : QStringLiteral("Saved and applied to its launchers");
        refreshMenu();
    }
    return r;
}

void AppImageManager::refreshMenu() const
{
    if (m_paths.refreshCommand.isEmpty() || QStandardPaths::findExecutable(m_paths.refreshCommand).isEmpty()) {
        return;
    }
    QProcess::startDetached(m_paths.refreshCommand, {});
}

OpResult AppImageManager::addToMenu(const QString &path) const
{
    OpResult r;
    const Prepared p = prepare(path);
    if (!p.ok) {
        r.message = QStringLiteral("%1 could not be read").arg(path);
        return r;
    }
    const QString abs = QFileInfo(path).absoluteFilePath();
    const AppSettings s = settings(abs);
    const QString file = m_paths.applications + QLatin1Char('/') + launcherFileName(p.id);
    if (!writeLauncher(file, buildLauncher(abs, p.id, p.data, s, false), false)) {
        r.message = QStringLiteral("Could not write %1").arg(file);
        return r;
    }
    refreshMenu();
    r.ok = true;
    r.path = file;
    r.message = QStringLiteral("%1 added to the application menu").arg(p.data.name);
    return r;
}

QStringList AppImageManager::managedFilesFor(const QString &id) const
{
    QStringList out;
    for (const QString &dir : {m_paths.applications, m_paths.desktop, m_paths.autostart}) {
        const QString f = dir + QLatin1Char('/') + launcherFileName(id);
        if (QFileInfo::exists(f)) {
            out << f;
        }
    }
    return out;
}

OpResult AppImageManager::removeFromMenu(const QString &path) const
{
    OpResult r;
    const QString file = findManaged(m_paths.applications, QFileInfo(path).absoluteFilePath());
    if (file.isEmpty()) {
        r.ok = true;
        r.message = QStringLiteral("It was not in the menu");
        return r;
    }
    const QString id = state(path).id;
    r.ok = discard(file);
    r.path = file;
    if (r.ok && managedFilesFor(id).isEmpty()) {
        removeIcons(id);
    }
    refreshMenu();
    r.message =
        r.ok ? QStringLiteral("Removed from the application menu") : QStringLiteral("Could not remove %1").arg(file);
    return r;
}

OpResult AppImageManager::setShortcut(const QString &path, bool on) const
{
    OpResult r;
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (!on) {
        const QString file = findManaged(m_paths.desktop, abs);
        const QString id = state(path).id;
        r.ok = file.isEmpty() || discard(file);
        if (r.ok && !id.isEmpty() && managedFilesFor(id).isEmpty()) {
            removeIcons(id);
        }
        r.message = r.ok ? QStringLiteral("Desktop shortcut removed") : QStringLiteral("Could not remove the shortcut");
        return r;
    }
    const Prepared p = prepare(path);
    if (!p.ok) {
        r.message = QStringLiteral("%1 could not be read").arg(path);
        return r;
    }
    const QString file = m_paths.desktop + QLatin1Char('/') + launcherFileName(p.id);
    // Plasma only trusts a desktop shortcut that carries the executable bit.
    r.ok = writeLauncher(file, buildLauncher(abs, p.id, p.data, settings(abs), false), true);
    r.path = file;
    r.message = r.ok ? QStringLiteral("Desktop shortcut created") : QStringLiteral("Could not write %1").arg(file);
    return r;
}

OpResult AppImageManager::setAutostart(const QString &path, bool on) const
{
    OpResult r;
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (!on) {
        const QString file = findManaged(m_paths.autostart, abs);
        const QString id = state(path).id;
        r.ok = file.isEmpty() || discard(file);
        if (r.ok && !id.isEmpty() && managedFilesFor(id).isEmpty()) {
            removeIcons(id);
        }
        r.message = r.ok ? QStringLiteral("Autostart removed") : QStringLiteral("Could not remove the autostart entry");
        return r;
    }
    const Prepared p = prepare(path);
    if (!p.ok) {
        r.message = QStringLiteral("%1 could not be read").arg(path);
        return r;
    }
    const QString file = m_paths.autostart + QLatin1Char('/') + launcherFileName(p.id);
    r.ok = writeLauncher(file, buildLauncher(abs, p.id, p.data, settings(abs), true), false);
    r.path = file;
    r.message = r.ok ? QStringLiteral("It will start when you log in") : QStringLiteral("Could not write %1").arg(file);
    return r;
}

OpResult AppImageManager::runOnce(const QString &path) const
{
    OpResult r;
    if (!QFileInfo(path).isFile() || !isAppImage(path)) {
        r.message = QStringLiteral("Not an AppImage");
        return r;
    }
    if (!QFileInfo(path).isExecutable()) {
        QFile::setPermissions(path, QFile::permissions(path) | executablePerms());
    }
    const AppSettings s = settings(path);
    QStringList env = QProcess::systemEnvironment();
    env += s.env;
    QProcess proc;
    proc.setProgram(path);
    proc.setArguments(QProcess::splitCommand(s.args));
    proc.setEnvironment(env);
    r.ok = proc.startDetached();
    r.message = r.ok ? QStringLiteral("Started") : QStringLiteral("Could not start it");
    return r;
}

// ---------------------------------------------------------------- removal

RemovalPlan AppImageManager::planRemoval(const QString &path) const
{
    RemovalPlan plan;
    plan.path = QFileInfo(path).absoluteFilePath();
    plan.files << plan.path;
    const IntegrationState st = state(path);
    for (const QString &dir : {m_paths.applications, m_paths.desktop, m_paths.autostart}) {
        const QString f = findManaged(dir, plan.path);
        if (!f.isEmpty()) {
            plan.files << f;
        }
    }
    QString id = st.id;
    const AppImageInfo info = readAppImageInfo(path, false);
    const QString name = info.desktop.name.isEmpty() ? guessName(path) : info.desktop.name;
    if (id.isEmpty()) {
        id = uniqueId(plan.path, name);
    }
    QDirIterator icons(m_paths.icons, {QStringLiteral("wrangler-appimage-") + id + QStringLiteral(".*")}, QDir::Files,
                       QDirIterator::Subdirectories);
    while (icons.hasNext()) {
        plan.files << icons.next();
    }
    const QString prev = previousVersion(path);
    if (!prev.isEmpty()) {
        plan.files << prev;
    }

    // Folders that look like the app's own data. Suggestions only: the caller must opt in to each.
    QSet<QString> names;
    for (const QString &n : {name, id, guessName(path), info.iconName}) {
        if (!n.isEmpty()) {
            names.insert(normalised(n));
        }
    }
    for (const QString &root : m_paths.relatedRoots) {
        for (const QFileInfo &fi : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (names.contains(normalised(fi.fileName()))) {
                plan.related.append({fi.absoluteFilePath(), dirSize(fi.absoluteFilePath()),
                                     QStringLiteral("Folder name matches \"%1\"").arg(name)});
            }
        }
    }
    return plan;
}

OpResult AppImageManager::remove(const RemovalPlan &plan, const QStringList &relatedChosen) const
{
    OpResult r;
    r.ok = true;
    QStringList toRemove = plan.files;
    for (const QString &c : relatedChosen) {
        const bool known =
            std::any_of(plan.related.cbegin(), plan.related.cend(), [&](const RelatedDir &d) { return d.path == c; });
        if (known) {
            toRemove << c;
        } else {
            r.details << QStringLiteral("Skipped %1: not part of the removal plan").arg(c);
        }
    }
    const QString id = idFor(plan.path); // before the launchers that name it are gone
    for (const QString &f : std::as_const(toRemove)) {
        if (!discard(f)) {
            r.ok = false;
            r.details << QStringLiteral("Could not remove %1").arg(f);
        }
    }
    if (!id.isEmpty()) {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.remove(homeConfigGroup(id));
    }
    refreshMenu();
    r.message = r.ok ? QStringLiteral("Removed") : QStringLiteral("Some files could not be removed");
    return r;
}

// ---------------------------------------------------------------- health

QList<HealthIssue> AppImageManager::healthCheck() const
{
    QList<HealthIssue> issues;
    static const QRegularExpression appImageExec(
        QStringLiteral("^\\s*(?:env\\s+(?:\\S+=\\S+\\s+)*)?\"?([^\"\\s]+\\.appimage)"),
        QRegularExpression::CaseInsensitiveOption);

    for (const QString &dir : {m_paths.applications, m_paths.desktop, m_paths.autostart}) {
        for (const QString &f : QDir(dir).entryList({QStringLiteral("*.desktop")}, QDir::Files)) {
            const QString full = QDir(dir).filePath(f);
            const bool managed = desktopValue(full, ManagedKey) == QLatin1String("true");
            QString target = unescapeDesktop(desktopValue(full, PathKey));
            if (target.isEmpty()) {
                const auto m = appImageExec.match(unescapeDesktop(desktopValue(full, "Exec")));
                if (m.hasMatch()) {
                    target = m.captured(1);
                }
            }
            // Only call it broken when the folder is there and the file is not. A missing folder is often a drive
            // that is not plugged in or mounted right now, and its launchers are fine once it is.
            if (!target.isEmpty() && !QFileInfo::exists(target) && QDir::isAbsolutePath(target) &&
                QFileInfo(QFileInfo(target).absolutePath()).isDir()) {
                issues.append({HealthIssue::BrokenLauncher, full,
                               QStringLiteral("%1 points to %2, which no longer exists").arg(f, target), managed});
            }
        }
    }
    for (const QString &f : QDir(m_paths.library).entryList(QDir::Files)) {
        const QString full = QDir(m_paths.library).filePath(f);
        if (f.endsWith(QLatin1String(".appimage"), Qt::CaseInsensitive) && !QFileInfo(full).isExecutable()) {
            issues.append({HealthIssue::NotExecutable, full,
                           QStringLiteral("%1 is not executable, so it will not start").arg(f), true});
        }
    }
    return issues;
}

OpResult AppImageManager::fix(const HealthIssue &issue) const
{
    OpResult r;
    if (issue.kind == HealthIssue::NotExecutable) {
        r.ok = QFile::setPermissions(issue.path, QFile::permissions(issue.path) | executablePerms());
        r.message = r.ok ? QStringLiteral("Made executable") : QStringLiteral("Could not change permissions");
        return r;
    }
    QString id = QFileInfo(issue.path).completeBaseName();
    const bool ours = id.startsWith(QLatin1String("wrangler-appimage-"));
    id.remove(QStringLiteral("wrangler-appimage-"));
    r.ok = discard(issue.path);
    if (r.ok && ours && managedFilesFor(id).isEmpty()) {
        removeIcons(id);
    }
    refreshMenu();
    r.message = r.ok ? QStringLiteral("Launcher removed") : QStringLiteral("Could not remove the launcher");
    return r;
}

// ---------------------------------------------------------------- updates

QString AppImageManager::previousVersion(const QString &path) const
{
    const QString id = idFor(path);
    QSettings cfg(m_paths.configFile, QSettings::IniFormat);
    cfg.beginGroup(homeConfigGroup(id));
    const QString prev = cfg.value(QStringLiteral("previous")).toString();
    return (!prev.isEmpty() && QFileInfo::exists(prev)) ? prev : QString();
}

QStringList AppImageManager::installedAsset(const QString &path) const
{
    const QString id = idFor(path);
    QSettings cfg(m_paths.configFile, QSettings::IniFormat);
    cfg.beginGroup(homeConfigGroup(id));
    if (cfg.value(QStringLiteral("installedPath")).toString() != QFileInfo(path).absoluteFilePath()) {
        return {};
    }
    return {cfg.value(QStringLiteral("installedAsset")).toString(),
            cfg.value(QStringLiteral("installedSize")).toString(),
            cfg.value(QStringLiteral("installedTag")).toString()};
}

OpResult AppImageManager::installUpdate(const QString &oldPath, const QString &newFile, const QString &newName,
                                        const QString &asset, qint64 size, const QString &tag) const
{
    OpResult r;
    if (!isAppImage(newFile)) {
        r.message = QStringLiteral("The downloaded file is not a valid AppImage; nothing was changed");
        return r;
    }
    const QString oldAbs = QFileInfo(oldPath).absoluteFilePath();
    const QString id = idFor(oldAbs);

    // 1. The old version goes aside. Any older kept copy is only parked until the update has worked, so a failure
    //    at any step can put everything back as it was.
    QDir().mkpath(m_paths.previousDir());
    const QString prevPath = m_paths.previousDir() + QLatin1Char('/') + QFileInfo(oldAbs).fileName();
    QString oldPrev;
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        oldPrev = cfg.value(QStringLiteral("previous")).toString();
    }
    const QString parkedPrev = prevPath + QStringLiteral(".replaced");
    QFile::remove(parkedPrev);
    if (QFileInfo::exists(prevPath) && !moveFile(prevPath, parkedPrev)) {
        r.message = QStringLiteral("Could not make room for the old version; nothing was changed");
        return r;
    }
    auto unparkPrev = [&] {
        if (QFileInfo::exists(parkedPrev)) {
            moveFile(parkedPrev, prevPath);
        }
    };
    if (!moveFile(oldAbs, prevPath)) {
        QFile::remove(prevPath); // a partial copy, if any; the original is untouched
        unparkPrev();
        r.message = QStringLiteral("Could not set the old version aside; nothing was changed");
        return r;
    }
    // 2. The new one takes its place in the library.
    const QString newAbs = m_paths.library + QLatin1Char('/') +
                           (newName == QFileInfo(oldAbs).fileName() ? newName : uniqueName(m_paths.library, newName));
    if (!moveFile(newFile, newAbs) && !QFileInfo::exists(newAbs)) {
        // Put things back, across file systems too. If even that fails, say exactly where the old version is.
        const bool restored = moveFile(prevPath, oldAbs);
        unparkPrev();
        r.message = restored ? QStringLiteral("Could not move the new version into place; the old one was restored")
                             : QStringLiteral("Could not move the new version into place, nor put the old one back: "
                                              "it is kept at %1")
                                   .arg(prevPath);
        return r;
    }
    QFile::remove(parkedPrev);
    if (!oldPrev.isEmpty() && oldPrev != prevPath && QFileInfo::exists(oldPrev)) {
        discard(oldPrev); // only now that the update is in place
    }
    QFile::setPermissions(newAbs, QFile::permissions(newAbs) | executablePerms());

    // 3. Re-point launchers; carry settings over under the same id.
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        cfg.setValue(QStringLiteral("previous"), prevPath);
        cfg.setValue(QStringLiteral("previousOriginal"), oldAbs);
        cfg.setValue(QStringLiteral("installedPath"), newAbs);
        if (cfg.contains(QStringLiteral("path"))) {
            cfg.setValue(QStringLiteral("path"), newAbs);
        }
        cfg.setValue(QStringLiteral("installedAsset"), asset);
        cfg.setValue(QStringLiteral("installedSize"), QString::number(size));
        cfg.setValue(QStringLiteral("installedTag"), tag);
    }
    // Launchers still name the old path; rewrite each with the new one.
    repoint(id, oldAbs, newAbs);
    refreshMenu();
    r.ok = true;
    r.path = newAbs;
    r.message = QStringLiteral("Updated. The previous version is kept so you can roll back.");
    return r;
}

void AppImageManager::repoint(const QString &id, const QString &oldAbs, const QString &newAbs) const
{
    for (const QString &dir : {m_paths.applications, m_paths.desktop, m_paths.autostart}) {
        const QString file = findManaged(dir, oldAbs);
        if (file.isEmpty()) {
            continue;
        }
        const bool autostart = dir == m_paths.autostart;
        AppSettings s;
        {
            QSettings cfg(m_paths.configFile, QSettings::IniFormat);
            cfg.beginGroup(homeConfigGroup(id));
            s.args = cfg.value(QStringLiteral("args")).toString();
            s.env = cfg.value(QStringLiteral("env")).toStringList();
            s.firejail = cfg.value(QStringLiteral("firejail")).toBool();
        }
        writeLauncher(file, buildLauncher(newAbs, id, readLauncher(file), s, autostart), dir == m_paths.desktop);
    }
}

OpResult AppImageManager::rollback(const QString &path) const
{
    OpResult r;
    const QString abs = QFileInfo(path).absoluteFilePath();
    const QString id = idFor(abs);
    QString prev, original;
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        prev = cfg.value(QStringLiteral("previous")).toString();
        original = cfg.value(QStringLiteral("previousOriginal")).toString();
    }
    if (prev.isEmpty() || !QFileInfo::exists(prev) || original.isEmpty()) {
        r.message = QStringLiteral("There is no previous version to roll back to");
        return r;
    }
    QDir().mkpath(m_paths.updateDir());
    const QString parked =
        m_paths.updateDir() + QLatin1Char('/') + QFileInfo(abs).fileName() + QStringLiteral(".rolledback");
    QFile::remove(parked);
    if (!QFile::rename(abs, parked)) {
        r.message = QStringLiteral("Could not set the current version aside");
        return r;
    }
    if (!QFile::rename(prev, original)) {
        QFile::rename(parked, abs);
        r.message = QStringLiteral("Could not restore the previous version; nothing was changed");
        return r;
    }
    // The version we just replaced becomes the new "previous", so rolling back twice returns to where we were.
    const QString newPrev = m_paths.previousDir() + QLatin1Char('/') + QFileInfo(abs).fileName();
    QDir().mkpath(m_paths.previousDir());
    QFile::remove(newPrev);
    QFile::rename(parked, newPrev);
    {
        QSettings cfg(m_paths.configFile, QSettings::IniFormat);
        cfg.beginGroup(homeConfigGroup(id));
        cfg.setValue(QStringLiteral("previous"), newPrev);
        cfg.setValue(QStringLiteral("previousOriginal"), abs);
        cfg.setValue(QStringLiteral("installedPath"), original);
        if (cfg.contains(QStringLiteral("path"))) {
            cfg.setValue(QStringLiteral("path"), original);
        }
        cfg.remove(QStringLiteral("installedAsset"));
        cfg.remove(QStringLiteral("installedSize"));
        cfg.remove(QStringLiteral("installedTag"));
    }
    for (const QString &dir : {m_paths.applications, m_paths.desktop, m_paths.autostart}) {
        const QString file = findManaged(dir, abs);
        if (file.isEmpty()) {
            continue;
        }
        AppSettings s;
        {
            QSettings cfg(m_paths.configFile, QSettings::IniFormat);
            cfg.beginGroup(homeConfigGroup(id));
            s.args = cfg.value(QStringLiteral("args")).toString();
            s.env = cfg.value(QStringLiteral("env")).toStringList();
            s.firejail = cfg.value(QStringLiteral("firejail")).toBool();
        }
        writeLauncher(file, buildLauncher(original, id, readLauncher(file), s, dir == m_paths.autostart),
                      dir == m_paths.desktop);
    }
    refreshMenu();
    r.ok = true;
    r.path = original;
    r.message = QStringLiteral("Rolled back to the previous version");
    return r;
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/AlpmOps.h"

#include "helper/AlpmInternal.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <alpm.h>

namespace Wrangler::Alpm
{
namespace
{
thread_local const Context *g_ctx = nullptr;

QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

void note(const QString &line)
{
    if (g_ctx && g_ctx->log) {
        g_ctx->log(line);
    }
}

void logCallback(void *, alpm_loglevel_t level, const char *fmt, va_list args)
{
    if (!(level & (ALPM_LOG_ERROR | ALPM_LOG_WARNING))) {
        return;
    }
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, args);
    note(QString::fromUtf8(buf).trimmed());
}

void eventCallback(void *, alpm_event_t *event)
{
    switch (event->type) {
    case ALPM_EVENT_PACKAGE_OPERATION_START:
        if (event->package_operation.operation == ALPM_PACKAGE_REMOVE) {
            note(QStringLiteral("removing %1 %2")
                     .arg(str(alpm_pkg_get_name(event->package_operation.oldpkg)),
                          str(alpm_pkg_get_version(event->package_operation.oldpkg))));
        }
        break;
    case ALPM_EVENT_SCRIPTLET_INFO:
        note(str(event->scriptlet_info.line).trimmed());
        break;
    case ALPM_EVENT_HOOK_RUN_START:
        note(QStringLiteral("running hook %1").arg(str(event->hook_run.desc)));
        break;
    default:
        break;
    }
}

void progressCallback(void *, alpm_progress_t progress, const char *, int percent, size_t howmany, size_t current)
{
    if (progress != ALPM_PROGRESS_REMOVE_START || !g_ctx || !g_ctx->progress || howmany == 0) {
        return;
    }
    g_ctx->progress(int(((current > 0 ? current - 1 : 0) * 100 + size_t(percent)) / howmany));
}

void questionCallback(void *, alpm_question_t *q)
{
    // A removal should never need to ask anything; if it does, answer "no" and say so.
    note(QStringLiteral("pacman asked a question (type %1); answering no").arg(int(q->type)));
}

struct Handle {
    alpm_handle_t *h = nullptr;
    QString error;
    explicit Handle(const Context &ctx)
    {
        alpm_errno_t err = ALPM_ERR_OK;
        h = alpm_initialize(ctx.root.toUtf8().constData(), ctx.dbPath.toUtf8().constData(), &err);
        if (!h) {
            error = QStringLiteral("Could not open the package database: %1").arg(str(alpm_strerror(err)));
            return;
        }
        if (!ctx.logFile.isEmpty()) {
            alpm_option_set_logfile(h, ctx.logFile.toUtf8().constData());
        }
        alpm_option_set_logcb(h, logCallback, nullptr);
        alpm_option_set_eventcb(h, eventCallback, nullptr);
        alpm_option_set_progresscb(h, progressCallback, nullptr);
        alpm_option_set_questioncb(h, questionCallback, nullptr);
    }
    ~Handle()
    {
        if (h) {
            alpm_release(h);
        }
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
};

struct ContextScope {
    explicit ContextScope(const Context &c) { g_ctx = &c; }
    ~ContextScope() { g_ctx = nullptr; }
};

Result fail(const QString &message, bool busy = false)
{
    Result r;
    r.error = message;
    r.busy = busy;
    return r;
}

QString depmissingText(alpm_list_t *data)
{
    QStringList parts;
    for (alpm_list_t *i = data; i; i = i->next) {
        auto *m = static_cast<alpm_depmissing_t *>(i->data);
        parts << QStringLiteral("%1 is needed by %2").arg(str(m->target), str(m->causingpkg));
    }
    return parts.join(QStringLiteral("; "));
}

const QRegularExpression &cacheName()
{
    static const QRegularExpression re(QStringLiteral("^(.+)-([^-]+-[^-]+)-([^-]+)\\.pkg\\.tar(\\.[A-Za-z0-9]+)?$"));
    return re;
}
} // namespace

bool validPackageName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$"));
    return !name.isEmpty() && name.size() <= 255 && re.match(name).hasMatch();
}

QString lockFilePath(const Context &ctx)
{
    return QDir(ctx.dbPath).filePath(QStringLiteral("db.lck"));
}

bool lockHeld(const Context &ctx)
{
    return QFileInfo::exists(lockFilePath(ctx));
}

QStringList runningPackageManagers()
{
    static const QSet<QString> names{QStringLiteral("pacman"), QStringLiteral("paru"),         QStringLiteral("yay"),
                                     QStringLiteral("pamac"),  QStringLiteral("pamac-daemon"), QStringLiteral("octopi"),
                                     QStringLiteral("makepkg")};
    QStringList found;
    for (const QString &pid : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        pid.toInt(&numeric);
        if (!numeric) {
            continue;
        }
        QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
        if (comm.open(QIODevice::ReadOnly)) {
            const QString name = QString::fromUtf8(comm.readAll()).trimmed();
            if (names.contains(name) && !found.contains(name)) {
                found << name;
            }
        }
    }
    return found;
}

QStringList holdPackages(const Context &ctx)
{
    QStringList hold;
    // pacman-conf applies pacman's own parsing, Include= files and all. The file is read directly as well, so a
    // missing or failing pacman-conf can only ever add protection, never remove it.
    QProcess p;
    p.start(QStringLiteral("pacman-conf"), {QStringLiteral("--config"), ctx.confFile, QStringLiteral("HoldPkg")});
    if (p.waitForFinished(10000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0) {
        for (const QString &line :
             QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            // One bare value per line; "HoldPkg = value" if pacman-conf ever prints it that way.
            const QString v = line.contains(QLatin1Char('=')) ? line.section(QLatin1Char('='), 1) : line;
            hold << v.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        }
    } else if (p.state() != QProcess::NotRunning) {
        p.kill();
        p.waitForFinished(1000);
    }
    QFile f(ctx.confFile);
    if (f.open(QIODevice::ReadOnly)) {
        static const QRegularExpression holdLine(QStringLiteral("^HoldPkg\\s*="));
        while (!f.atEnd()) {
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            if (holdLine.match(line).hasMatch()) {
                hold << line.section(QLatin1Char('='), 1)
                            .split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            }
        }
    }
    hold.removeDuplicates();
    return hold;
}

Result removePackages(const Context &ctx, const QStringList &names, bool nosave)
{
    ContextScope scope(ctx);
    if (names.isEmpty()) {
        return fail(QStringLiteral("No packages were given"));
    }
    if (names.size() > 2000) {
        return fail(QStringLiteral("Too many packages in one transaction"));
    }
    for (const QString &n : names) {
        if (!validPackageName(n)) {
            return fail(QStringLiteral("\"%1\" is not a valid package name").arg(n));
        }
    }
    const QStringList holdList = ctx.confFile.isEmpty() ? QStringList() : holdPackages(ctx);
    const QSet<QString> hold(holdList.begin(), holdList.end());
    for (const QString &n : names) {
        if (hold.contains(n)) {
            return fail(QStringLiteral("%1 is listed in HoldPkg in pacman.conf; Wrangler will not remove it").arg(n));
        }
    }

    Handle handle(ctx);
    if (!handle.h) {
        return fail(handle.error);
    }
    alpm_db_t *local = alpm_get_localdb(handle.h);
    QList<alpm_pkg_t *> pkgs;
    for (const QString &n : names) {
        alpm_pkg_t *p = alpm_db_get_pkg(local, n.toUtf8().constData());
        if (!p) {
            return fail(QStringLiteral("%1 is not installed").arg(n));
        }
        pkgs << p;
    }

    if (alpm_trans_init(handle.h, nosave ? ALPM_TRANS_FLAG_NOSAVE : 0) != 0) {
        const alpm_errno_t e = alpm_errno(handle.h);
        const bool busy = e == ALPM_ERR_HANDLE_LOCK;
        return fail(busy ? QStringLiteral("Another package manager is running (%1)")
                               .arg(runningPackageManagers().join(QStringLiteral(", ")))
                         : QStringLiteral("Could not start the transaction: %1").arg(str(alpm_strerror(e))),
                    busy);
    }
    for (alpm_pkg_t *p : std::as_const(pkgs)) {
        if (alpm_remove_pkg(handle.h, p) != 0) {
            const QString msg = QStringLiteral("Could not queue %1: %2")
                                    .arg(str(alpm_pkg_get_name(p)), str(alpm_strerror(alpm_errno(handle.h))));
            alpm_trans_release(handle.h);
            return fail(msg);
        }
    }
    alpm_list_t *data = nullptr;
    if (alpm_trans_prepare(handle.h, &data) != 0) {
        const alpm_errno_t err = alpm_errno(handle.h);
        const QString detail = err == ALPM_ERR_UNSATISFIED_DEPS ? depmissingText(data) : QString();
        const QString msg =
            QStringLiteral("The removal cannot proceed: %1").arg(detail.isEmpty() ? str(alpm_strerror(err)) : detail);
        freeTransData(err, data);
        alpm_trans_release(handle.h);
        return fail(msg);
    }

    // The preview the user confirmed named exactly these packages; anything extra means the system
    // changed since, or the plan was wrong. Either way, stop.
    QSet<QString> wanted(names.begin(), names.end()), planned;
    for (alpm_list_t *i = alpm_trans_get_remove(handle.h); i; i = i->next) {
        planned.insert(str(alpm_pkg_get_name(static_cast<alpm_pkg_t *>(i->data))));
    }
    if (planned != wanted) {
        QStringList extra = (planned - wanted).values();
        extra.sort();
        alpm_trans_release(handle.h);
        return fail(
            QStringLiteral("The transaction would also remove %1, which was not requested. Nothing was changed.")
                .arg(extra.join(QStringLiteral(", "))));
    }

    note(QStringLiteral("removing %1 package(s)").arg(names.size()));
    if (alpm_trans_commit(handle.h, &data) != 0) {
        const alpm_errno_t err = alpm_errno(handle.h);
        const QString msg = QStringLiteral("The removal failed: %1").arg(str(alpm_strerror(err)));
        freeTransData(err, data);
        alpm_trans_release(handle.h);
        return fail(msg);
    }
    alpm_trans_release(handle.h);
    Result r;
    r.ok = true;
    r.affected = names;
    return r;
}

Result setReason(const Context &ctx, const QStringList &names, bool explicitReason)
{
    ContextScope scope(ctx);
    for (const QString &n : names) {
        if (!validPackageName(n)) {
            return fail(QStringLiteral("\"%1\" is not a valid package name").arg(n));
        }
    }
    if (names.isEmpty()) {
        return fail(QStringLiteral("No packages were given"));
    }
    Handle handle(ctx);
    if (!handle.h) {
        return fail(handle.error);
    }
    if (alpm_trans_init(handle.h, 0) != 0) {
        const bool busy = alpm_errno(handle.h) == ALPM_ERR_HANDLE_LOCK;
        return fail(busy ? QStringLiteral("Another package manager is running")
                         : QStringLiteral("Could not take the database lock"),
                    busy);
    }
    Result r;
    r.ok = true;
    for (const QString &n : names) {
        alpm_pkg_t *p = alpm_db_get_pkg(alpm_get_localdb(handle.h), n.toUtf8().constData());
        if (!p || alpm_pkg_set_reason(p, explicitReason ? ALPM_PKG_REASON_EXPLICIT : ALPM_PKG_REASON_DEPEND) != 0) {
            r.ok = false;
            r.error = QStringLiteral("Could not change the install reason of %1").arg(n);
            break;
        }
        r.affected << n;
    }
    alpm_trans_release(handle.h);
    return r;
}

QList<CacheFile> cacheFiles(const Context &ctx)
{
    QList<CacheFile> out;
    Handle handle(ctx);
    alpm_db_t *local = handle.h ? alpm_get_localdb(handle.h) : nullptr;
    const QDir dir(ctx.cacheDir);
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::NoSymLinks)) {
        const auto m = cacheName().match(fi.fileName());
        if (!m.hasMatch() || fi.fileName().endsWith(QLatin1String(".sig"))) {
            continue;
        }
        CacheFile c;
        c.path = fi.absoluteFilePath();
        c.packageName = m.captured(1);
        c.version = m.captured(2);
        c.size = fi.size();
        if (local) {
            if (alpm_pkg_t *p = alpm_db_get_pkg(local, c.packageName.toUtf8().constData())) {
                c.packageInstalled = true;
                c.installed = str(alpm_pkg_get_version(p)) == c.version;
            }
        }
        out.append(c);
    }
    return out;
}

QList<CacheFile> cacheCleanPlan(const Context &ctx, int keep, bool removeUninstalled)
{
    QHash<QString, QList<CacheFile>> byName;
    for (const CacheFile &c : cacheFiles(ctx)) {
        byName[c.packageName].append(c);
    }
    QList<CacheFile> doomed;
    for (auto it = byName.begin(); it != byName.end(); ++it) {
        QList<CacheFile> &files = it.value();
        std::sort(files.begin(), files.end(), [](const CacheFile &a, const CacheFile &b) {
            return alpm_pkg_vercmp(a.version.toUtf8().constData(), b.version.toUtf8().constData()) > 0; // newest first
        });
        const bool installed = files.first().packageInstalled;
        for (qsizetype i = 0; i < files.size(); ++i) {
            const bool tooOld = i >= keep;
            // The installed version is always kept, however old, so a reinstall never needs the network.
            if (installed ? (tooOld && !files.at(i).installed) : removeUninstalled) {
                doomed.append(files.at(i));
            }
        }
    }
    std::sort(doomed.begin(), doomed.end(), [](const CacheFile &a, const CacheFile &b) { return a.path < b.path; });
    return doomed;
}

Result removeCacheFiles(const Context &ctx, const QStringList &files)
{
    Result r;
    const QString base = QFileInfo(ctx.cacheDir).canonicalFilePath();
    if (base.isEmpty()) {
        return fail(QStringLiteral("The package cache folder does not exist"));
    }
    for (const QString &f : files) {
        const QFileInfo fi(f);
        // Package files directly inside the cache folder: no symlinks, no sub-folders, no other file types.
        if (fi.isSymLink() || !fi.isFile() || fi.canonicalPath() != base ||
            !cacheName().match(fi.fileName()).hasMatch()) {
            return fail(QStringLiteral("Refusing to delete %1: it is not a package file in the cache").arg(f));
        }
    }
    for (const QString &f : files) {
        if (QFile::remove(f)) {
            r.affected << f;
        }
        QFile::remove(f + QStringLiteral(".sig"));
    }
    r.ok = r.affected.size() == files.size();
    if (!r.ok) {
        r.error = QStringLiteral("Some files could not be deleted");
    }
    return r;
}
QSet<QString> ownedPaths(const QString &dbPath, const QStringList &prefixes)
{
    QSet<QString> out;
    const QDir local(dbPath + QStringLiteral("/local"));
    for (const QFileInfo &pkg : local.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile f(pkg.absoluteFilePath() + QStringLiteral("/files"));
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        while (!f.atEnd()) {
            QString line = QString::fromUtf8(f.readLine()).trimmed();
            for (const QString &prefix : prefixes) {
                if (line.startsWith(prefix)) {
                    while (line.endsWith(QLatin1Char('/'))) {
                        line.chop(1);
                    }
                    out.insert(QLatin1Char('/') + line);
                    break;
                }
            }
        }
    }
    return out;
}

Result removeUnmanaged(const Context &ctx, const QStringList &paths)
{
    static const QStringList standard{QStringLiteral("bin"),   QStringLiteral("sbin"),    QStringLiteral("etc"),
                                      QStringLiteral("games"), QStringLiteral("include"), QStringLiteral("lib"),
                                      QStringLiteral("lib64"), QStringLiteral("libexec"), QStringLiteral("man"),
                                      QStringLiteral("share"), QStringLiteral("src")};
    const QString root = QDir::cleanPath(ctx.root);
    const QSet<QString> owned = ownedPaths(ctx.dbPath, {QStringLiteral("opt/"), QStringLiteral("usr/local/")});
    QSet<QString> ownedAbove;
    for (const QString &o : owned) {
        QString cur = o;
        while (cur.size() > 1) {
            ownedAbove.insert(cur);
            cur.truncate(cur.lastIndexOf(QLatin1Char('/')));
        }
    }
    if (paths.isEmpty()) {
        return fail(QStringLiteral("Nothing to remove"));
    }
    for (const QString &p : paths) {
        if (p.isEmpty() || QDir::cleanPath(p) != p || !QDir::isAbsolutePath(p)) {
            return fail(QStringLiteral("Refusing %1: not a plain absolute path").arg(p));
        }
        const QString base = root == QLatin1String("/") ? QString() : root;
        if (!p.startsWith(base + QLatin1Char('/'))) {
            return fail(QStringLiteral("Refusing %1: outside the system folders").arg(p));
        }
        const QString logical = p.mid(base.size()); // "/opt/foo"
        const QStringList parts = logical.mid(1).split(QLatin1Char('/'));
        bool allowed = false;
        if (parts.first() == QLatin1String("opt")) {
            allowed = parts.size() == 2;
        } else if (parts.size() >= 3 && parts.at(0) == QLatin1String("usr") && parts.at(1) == QLatin1String("local")) {
            allowed = standard.contains(parts.at(2)) ? (parts.size() == 4 && parts.at(2) != QLatin1String("man"))
                                                     : parts.size() == 3;
        }
        if (!allowed) {
            return fail(QStringLiteral("Refusing %1: not something installed by hand in /opt or /usr/local").arg(p));
        }
        const QFileInfo fi(p);
        if (!fi.isSymLink() && !fi.exists()) {
            return fail(QStringLiteral("%1 does not exist").arg(p));
        }
        // Everything above it must be the real folder: no symlink may steer the deletion somewhere else.
        const QFileInfo parent(fi.absolutePath());
        if (parent.canonicalFilePath() != QDir::cleanPath(parent.absoluteFilePath())) {
            return fail(QStringLiteral("Refusing %1: it is reached through a symbolic link").arg(p));
        }
        if (ownedAbove.contains(logical)) {
            return fail(QStringLiteral("Refusing %1: a package owns it, remove that package instead").arg(p));
        }
    }
    Result r;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        const bool done = (fi.isDir() && !fi.isSymLink()) ? QDir(p).removeRecursively() : QFile::remove(p);
        if (done) {
            r.affected << p;
        }
    }
    r.ok = r.affected.size() == paths.size();
    if (!r.ok) {
        r.error = QStringLiteral("Some of it could not be deleted");
    }
    return r;
}

QString enableMultilibText(const QString &conf, bool *already, bool *changed)
{
    *already = *changed = false;
    const QStringList lines = conf.split(QLatin1Char('\n'));
    QStringList out;
    for (int i = 0; i < lines.size(); ++i) {
        const QString t = lines.at(i).trimmed();
        if (t == QLatin1String("[multilib]")) {
            *already = true;
        }
        if (!*already && !*changed && t == QLatin1String("#[multilib]")) {
            // The Include line that belongs to it follows (possibly after comments, never after another header).
            int inc = -1;
            for (int j = i + 1; j < lines.size() && j <= i + 3; ++j) {
                const QString u = lines.at(j).trimmed();
                if (u.startsWith(QLatin1Char('[')) || u.startsWith(QLatin1String("#["))) {
                    break;
                }
                if (u.startsWith(QLatin1String("#Include")) || u.startsWith(QLatin1String("# Include"))) {
                    inc = j;
                    break;
                }
            }
            if (inc > 0) {
                out << QStringLiteral("[multilib]");
                for (int j = i + 1; j < inc; ++j) {
                    out << lines.at(j);
                }
                QString includeLine = lines.at(inc);
                includeLine.remove(QRegularExpression(QStringLiteral("^\\s*#\\s*")));
                out << includeLine;
                i = inc;
                *changed = true;
                continue;
            }
        }
        out << lines.at(i);
    }
    return *changed ? out.join(QLatin1Char('\n')) : conf;
}
} // namespace Wrangler::Alpm

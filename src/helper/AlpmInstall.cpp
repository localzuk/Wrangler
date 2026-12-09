// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/AlpmOps.h"

#include "helper/AlpmInternal.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <alpm.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace Wrangler::Alpm
{
namespace
{
thread_local const Context *g_ctx = nullptr;
thread_local QStringList *g_warnings = nullptr;
// Installed packages this transaction may remove because a new package takes over from them (Plan::takeovers): a
// conflict with one of these is answered "remove it"; with any other package, "no".
thread_local const QSet<QString> *g_mayRemove = nullptr;

// How far the transaction has got, for the progress page. A package can be several files downloaded side by side,
// so the download is counted over all of them against the size the plan promised.
struct Transfer {
    qint64 expected = 0;         // bytes the plan says must be downloaded in all (0 when not known)
    QHash<QString, qint64> done; // per file: bytes so far, or the whole file once it has completed
    QString phase, text;
    int step = 0, steps = 0, percent = -1;
    qint64 lastEmitMs = -1;
    QString lastPhase;
    int lastStep = -1;
    QElapsedTimer clock;
    double rate = 0;
    qint64 lastSampleMs = 0, lastSampleBytes = 0;

    qint64 downloaded() const
    {
        qint64 sum = 0;
        for (auto it = done.cbegin(); it != done.cend(); ++it) {
            sum += it.value();
        }
        return sum;
    }
};
thread_local Transfer g_xfer;

void emitStatus(bool force = false)
{
    if (!g_ctx || !g_ctx->status) {
        return;
    }
    Transfer &x = g_xfer;
    if (!x.clock.isValid()) {
        x.clock.start();
    }
    const qint64 now = x.clock.elapsed();
    // The byte counts fire many times a second and the page does not need them all; but a new phase or the next
    // package is news, and is always passed on.
    const bool news = x.phase != x.lastPhase || x.step != x.lastStep;
    if (!force && !news && x.lastEmitMs >= 0 && now - x.lastEmitMs < 250) {
        return;
    }
    x.lastEmitMs = now;
    x.lastPhase = x.phase;
    x.lastStep = x.step;
    qint64 done = -1, total = -1;
    if (x.phase == QLatin1String("download") && x.expected > 0) {
        done = qMin(x.downloaded(), x.expected);
        total = x.expected;
        // Speed over the last stretch of at least half a second, smoothed.
        if (now - x.lastSampleMs >= 500) {
            const double instant = double(done - x.lastSampleBytes) * 1000.0 / double(now - x.lastSampleMs);
            x.rate = x.rate <= 0 ? qMax(0.0, instant) : x.rate * 0.7 + qMax(0.0, instant) * 0.3;
            x.lastSampleMs = now;
            x.lastSampleBytes = done;
        }
    }
    QVariantMap m{{QStringLiteral("phase"), x.phase},     {QStringLiteral("text"), x.text},
                  {QStringLiteral("done"), double(done)}, {QStringLiteral("total"), double(total)},
                  {QStringLiteral("rate"), x.rate},       {QStringLiteral("step"), x.step},
                  {QStringLiteral("steps"), x.steps},     {QStringLiteral("percent"), x.percent}};
    if (x.phase == QLatin1String("download") && total > 0) {
        m[QStringLiteral("percent")] = int(done * 100 / total);
    }
    g_ctx->status(m);
}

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

void logCb(void *, alpm_loglevel_t level, const char *fmt, va_list args)
{
    if (!(level & (ALPM_LOG_ERROR | ALPM_LOG_WARNING))) {
        return;
    }
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, args);
    note(QString::fromUtf8(buf).trimmed());
}

void eventCb(void *, alpm_event_t *e)
{
    switch (e->type) {
    case ALPM_EVENT_PACKAGE_OPERATION_START: {
        const auto &op = e->package_operation;
        alpm_pkg_t *p = const_cast<alpm_pkg_t *>(op.newpkg ? op.newpkg : op.oldpkg);
        const char *verb = op.operation == ALPM_PACKAGE_INSTALL     ? "installing"
                           : op.operation == ALPM_PACKAGE_UPGRADE   ? "upgrading"
                           : op.operation == ALPM_PACKAGE_REINSTALL ? "reinstalling"
                                                                    : "removing";
        note(QStringLiteral("%1 %2 %3")
                 .arg(QLatin1String(verb), str(alpm_pkg_get_name(p)), str(alpm_pkg_get_version(p))));
        break;
    }
    case ALPM_EVENT_SCRIPTLET_INFO:
        note(str(e->scriptlet_info.line).trimmed());
        break;
    case ALPM_EVENT_HOOK_RUN_START:
        note(QStringLiteral("running hook %1").arg(str(e->hook_run.desc)));
        g_xfer.phase = QStringLiteral("hooks");
        g_xfer.text = QStringLiteral("Running hook: %1").arg(str(e->hook_run.desc));
        g_xfer.step = int(e->hook_run.position);
        g_xfer.steps = int(e->hook_run.total);
        g_xfer.percent = g_xfer.steps > 0 ? int(g_xfer.step * 100 / g_xfer.steps) : -1;
        emitStatus();
        break;
    case ALPM_EVENT_DB_RETRIEVE_START:
        note(QStringLiteral("refreshing package databases"));
        break;
    case ALPM_EVENT_INTEGRITY_START:
        note(QStringLiteral("checking package integrity"));
        g_xfer.phase = QStringLiteral("verify");
        g_xfer.text = QStringLiteral("Checking package integrity");
        g_xfer.percent = -1;
        emitStatus(true);
        break;
    default:
        break;
    }
}

void questionCb(void *, alpm_question_t *q)
{
    // Nothing in a Wrangler transaction may ask the user mid-way. Take the safe answer, and say what happened.
    switch (q->type) {
    case ALPM_QUESTION_SELECT_PROVIDER: {
        q->select_provider.use_index = 0;
        QStringList names;
        for (alpm_list_t *i = q->select_provider.providers; i; i = i->next) {
            names << str(alpm_pkg_get_name(static_cast<alpm_pkg_t *>(i->data)));
        }
        const QString msg =
            QStringLiteral("%1 can be provided by %2; using %3")
                .arg(str(q->select_provider.depend->name), names.join(QStringLiteral(", ")), names.value(0));
        note(msg);
        if (g_warnings && !g_warnings->contains(msg)) {
            g_warnings->append(msg);
        }
        break;
    }
    case ALPM_QUESTION_INSTALL_IGNOREPKG:
        q->install_ignorepkg.install = 0;
        break;
    case ALPM_QUESTION_REPLACE_PKG:
        q->replace.replace = 0;
        break;
    case ALPM_QUESTION_CONFLICT_PKG:
        q->conflict.remove =
            g_mayRemove && g_mayRemove->contains(str(alpm_pkg_get_name(q->conflict.conflict->package2))) ? 1 : 0;
        break;
    case ALPM_QUESTION_CORRUPTED_PKG:
        q->corrupted.remove = 0;
        break;
    case ALPM_QUESTION_REMOVE_PKGS:
        q->remove_pkgs.skip = 0;
        break;
    case ALPM_QUESTION_IMPORT_KEY:
        q->import_key.import = 0; // never trust a new key unattended
        note(QStringLiteral("a signing key is not trusted; refusing to import it automatically"));
        break;
    default:
        break;
    }
}

void downloadCb(void *, const char *filename, alpm_download_event_type_t event, void *data)
{
    const QString file = str(filename);
    Transfer &x = g_xfer;
    switch (event) {
    case ALPM_DOWNLOAD_INIT:
        note(QStringLiteral("downloading %1").arg(file));
        x.phase = QStringLiteral("download");
        x.text = QStringLiteral("Downloading %1").arg(file);
        x.done.insert(file, 0);
        emitStatus(true);
        break;
    case ALPM_DOWNLOAD_PROGRESS: {
        const auto *p = static_cast<alpm_download_event_progress_t *>(data);
        x.phase = QStringLiteral("download");
        x.text = QStringLiteral("Downloading %1").arg(file);
        x.done.insert(file, qint64(p->downloaded));
        if (x.expected <= 0 && p->total > 0 && g_ctx && g_ctx->progress) {
            g_ctx->progress(int(p->downloaded * 100 / p->total)); // size of the whole plan unknown: this file only
        }
        emitStatus();
        break;
    }
    case ALPM_DOWNLOAD_COMPLETED: {
        const auto *c = static_cast<alpm_download_event_completed_t *>(data);
        if (c->result >= 0 && c->total > 0) {
            x.done.insert(file, qint64(c->total));
        }
        emitStatus();
        break;
    }
    default:
        break;
    }
    if (x.expected > 0 && g_ctx && g_ctx->progress) {
        g_ctx->progress(int(qMin(x.downloaded(), x.expected) * 100 / x.expected));
    }
}

void progressCb(void *, alpm_progress_t progress, const char *pkgname, int percent, size_t howmany, size_t current)
{
    Transfer &x = g_xfer;
    const QString name = str(pkgname);
    const int overall =
        howmany > 0 ? int(((current > 0 ? current - 1 : 0) * 100 + size_t(percent)) / howmany) : percent;
    switch (progress) {
    case ALPM_PROGRESS_ADD_START:
    case ALPM_PROGRESS_UPGRADE_START:
    case ALPM_PROGRESS_REINSTALL_START:
    case ALPM_PROGRESS_DOWNGRADE_START:
        x.phase = QStringLiteral("install");
        x.text = QStringLiteral("%1 %2").arg(
            progress == ALPM_PROGRESS_ADD_START ? QStringLiteral("Installing") : QStringLiteral("Upgrading"), name);
        break;
    case ALPM_PROGRESS_INTEGRITY_START:
        x.phase = QStringLiteral("verify");
        x.text = QStringLiteral("Checking package integrity");
        break;
    case ALPM_PROGRESS_CONFLICTS_START:
        x.phase = QStringLiteral("verify");
        x.text = QStringLiteral("Checking for file conflicts");
        break;
    case ALPM_PROGRESS_DISKSPACE_START:
        x.phase = QStringLiteral("verify");
        x.text = QStringLiteral("Checking there is enough disk space");
        break;
    case ALPM_PROGRESS_LOAD_START:
        x.phase = QStringLiteral("verify");
        x.text = QStringLiteral("Loading package files");
        break;
    case ALPM_PROGRESS_KEYRING_START:
        x.phase = QStringLiteral("verify");
        x.text = QStringLiteral("Checking signing keys");
        break;
    case ALPM_PROGRESS_REMOVE_START:
        x.phase = QStringLiteral("remove");
        x.text = QStringLiteral("Removing %1").arg(name);
        break;
    }
    x.step = int(current);
    x.steps = int(howmany);
    x.percent = overall;
    if (g_ctx && g_ctx->progress && progress != ALPM_PROGRESS_REMOVE_START) {
        g_ctx->progress(overall);
    }
    emitStatus();
}

int parseSigLevel(const QStringList &tokens, int inherited)
{
    // Same words as pacman.conf. Package*/Database* apply to one side only; bare words apply to both.
    if (tokens.isEmpty()) {
        return inherited;
    }
    int level = 0;
    auto pkg = [&](int bits) { level = (level & ~(ALPM_SIG_PACKAGE | ALPM_SIG_PACKAGE_OPTIONAL)) | bits; };
    auto db = [&](int bits) { level = (level & ~(ALPM_SIG_DATABASE | ALPM_SIG_DATABASE_OPTIONAL)) | bits; };
    for (const QString &t : tokens) {
        const bool onlyPkg = t.startsWith(QLatin1String("Package")), onlyDb = t.startsWith(QLatin1String("Database"));
        const QString w = onlyPkg ? t.mid(7) : (onlyDb ? t.mid(8) : t);
        auto apply = [&](int pkgBits, int dbBits) {
            if (!onlyDb) {
                pkg(pkgBits);
            }
            if (!onlyPkg) {
                db(dbBits);
            }
        };
        if (w == QLatin1String("Never")) {
            apply(0, 0);
        } else if (w == QLatin1String("Optional")) {
            apply(ALPM_SIG_PACKAGE | ALPM_SIG_PACKAGE_OPTIONAL, ALPM_SIG_DATABASE | ALPM_SIG_DATABASE_OPTIONAL);
        } else if (w == QLatin1String("Required")) {
            apply(ALPM_SIG_PACKAGE, ALPM_SIG_DATABASE);
        } else if (w == QLatin1String("TrustedOnly")) {
            if (!onlyDb) {
                level &= ~(ALPM_SIG_PACKAGE_MARGINAL_OK | ALPM_SIG_PACKAGE_UNKNOWN_OK);
            }
            if (!onlyPkg) {
                level &= ~(ALPM_SIG_DATABASE_MARGINAL_OK | ALPM_SIG_DATABASE_UNKNOWN_OK);
            }
        } else if (w == QLatin1String("TrustAll")) {
            if (!onlyDb) {
                level |= ALPM_SIG_PACKAGE_MARGINAL_OK | ALPM_SIG_PACKAGE_UNKNOWN_OK;
            }
            if (!onlyPkg) {
                level |= ALPM_SIG_DATABASE_MARGINAL_OK | ALPM_SIG_DATABASE_UNKNOWN_OK;
            }
        }
    }
    return level;
}

// The values pacman-conf prints for one directive. Asked for a single directive it prints bare values, one per
// line; with --verbose (or several directives) it prints "Key = value". Both are accepted.
QStringList confValues(const QString &confFile, const QStringList &args)
{
    QProcess p;
    p.start(QStringLiteral("pacman-conf"), QStringList{QStringLiteral("--config"), confFile} + args);
    if (!p.waitForFinished(10000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        if (p.state() != QProcess::NotRunning) {
            p.kill();
            p.waitForFinished(1000);
        }
        return {};
    }
    QStringList out;
    for (const QString &line :
         QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString v =
            (line.contains(QLatin1String(" = ")) ? line.section(QLatin1String(" = "), 1) : line).trimmed();
        if (!v.isEmpty()) {
            out << v;
        }
    }
    return out;
}

struct Handle {
    alpm_handle_t *h = nullptr;
    QString error;
    // `fileLists`: open the repositories' file lists (pacman -F's .files) instead of the package lists, so the sync
    // packages know which files they contain.
    Handle(const Context &ctx, bool servers, bool verify = true, bool fileLists = false)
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
        alpm_option_set_logcb(h, logCb, nullptr);
        alpm_option_set_eventcb(h, eventCb, nullptr);
        alpm_option_set_questioncb(h, questionCb, nullptr);
        alpm_option_set_dlcb(h, downloadCb, nullptr);
        alpm_option_set_progresscb(h, progressCb, nullptr);
        if (!ctx.cacheDir.isEmpty()) {
            alpm_option_add_cachedir(h, ctx.cacheDir.toUtf8().constData());
        }
        if (!ctx.gpgDir.isEmpty()) {
            alpm_option_set_gpgdir(h, ctx.gpgDir.toUtf8().constData());
        }
        for (const QString &a : ctx.architectures) {
            alpm_option_add_architecture(h, a.toUtf8().constData());
        }
        for (const QString &i : ctx.ignorePkgs) {
            alpm_option_add_ignorepkg(h, i.toUtf8().constData());
        }
        if (ctx.localFileSigLevel >= 0) {
            alpm_option_set_local_file_siglevel(h, ctx.localFileSigLevel);
        }
        if (ctx.remoteFileSigLevel >= 0) {
            alpm_option_set_remote_file_siglevel(h, ctx.remoteFileSigLevel);
        }
        if (fileLists) {
            alpm_option_set_dbext(h, ".files");
        }
        for (const RepoSpec &r : ctx.repos) {
            // A read-only plan runs unprivileged and cannot read the keyring, so it does not verify database
            // signatures; the privileged install and refresh do, with the levels pacman.conf asks for.
            const int level = (!servers || !verify) ? 0 : (r.sigLevel >= 0 ? r.sigLevel : ALPM_SIG_USE_DEFAULT);
            alpm_db_t *db = alpm_register_syncdb(h, r.name.toUtf8().constData(), level);
            if (db && servers) {
                for (const QString &s : r.servers) {
                    alpm_db_add_server(db, s.toUtf8().constData());
                }
            }
        }
    }
    ~Handle()
    {
        if (h) {
            alpm_release(h);
        }
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;

    alpm_list_t *syncDbs() const { return alpm_get_syncdbs(h); }
};

QString failureText(alpm_handle_t *h, alpm_list_t *data)
{
    const alpm_errno_t e = alpm_errno(h);
    QStringList detail;
    for (alpm_list_t *i = data; i; i = i->next) {
        switch (e) {
        case ALPM_ERR_UNSATISFIED_DEPS: {
            auto *m = static_cast<alpm_depmissing_t *>(i->data);
            char *dep = alpm_dep_compute_string(m->depend);
            detail << QStringLiteral("%1 needs %2").arg(str(m->target), str(dep));
            free(dep);
            break;
        }
        case ALPM_ERR_CONFLICTING_DEPS: {
            auto *c = static_cast<alpm_conflict_t *>(i->data);
            detail << QStringLiteral("%1 conflicts with %2")
                          .arg(str(alpm_pkg_get_name(c->package1)), str(alpm_pkg_get_name(c->package2)));
            break;
        }
        case ALPM_ERR_PKG_INVALID_SIG:
        case ALPM_ERR_PKG_INVALID_CHECKSUM:
        case ALPM_ERR_PKG_INVALID:
            detail << str(static_cast<const char *>(i->data));
            break;
        case ALPM_ERR_FILE_CONFLICTS: {
            // Which files, and whose: without this the user only learns that "something" clashed.
            auto *c = static_cast<alpm_fileconflict_t *>(i->data);
            if (c->type == ALPM_FILECONFLICT_TARGET) {
                detail
                    << QStringLiteral("%1 and %2 both contain %3").arg(str(c->target), str(c->ctarget), str(c->file));
            } else if (c->ctarget && *c->ctarget) {
                detail << QStringLiteral("%1: %2 exists in filesystem (owned by %3)")
                              .arg(str(c->target), str(c->file), str(c->ctarget));
            } else {
                detail << QStringLiteral("%1: %2 exists in filesystem").arg(str(c->target), str(c->file));
            }
            break;
        }
        default:
            break;
        }
    }
    return detail.isEmpty() ? str(alpm_strerror(e))
                            : str(alpm_strerror(e)) + QStringLiteral(": ") + detail.join(QStringLiteral("; "));
}

struct ScopedCtx {
    ScopedCtx(const Context &c, QStringList *warnings)
    {
        g_ctx = &c;
        g_warnings = warnings;
        g_xfer = Transfer(); // a fresh count for each transaction
    }
    ~ScopedCtx()
    {
        g_ctx = nullptr;
        g_warnings = nullptr;
    }
};

// Adds the targets; returns an error text, or empty.
QString queueTargets(alpm_handle_t *h, alpm_list_t *dbs, const QStringList &targets)
{
    alpm_db_t *local = alpm_get_localdb(h);
    for (const QString &t : targets) {
        alpm_pkg_t *pkg = alpm_find_dbs_satisfier(h, dbs, t.toUtf8().constData());
        if (!pkg) {
            return QStringLiteral("%1 was not found in any repository").arg(t);
        }
        if (alpm_pkg_t *have = alpm_db_get_pkg(local, alpm_pkg_get_name(pkg));
            have && alpm_pkg_vercmp(alpm_pkg_get_version(have), alpm_pkg_get_version(pkg)) == 0) {
            return QStringLiteral("%1 is already installed").arg(t);
        }
        if (alpm_add_pkg(h, pkg) != 0) {
            return QStringLiteral("Could not queue %1: %2").arg(t, str(alpm_strerror(alpm_errno(h))));
        }
    }
    return {};
}

Plan readPlan(alpm_handle_t *h, Plan plan)
{
    alpm_db_t *local = alpm_get_localdb(h);
    qint64 removedSize = 0, oldOfUpgraded = 0, newSize = 0;
    alpm_list_t *added = alpm_trans_get_add(h);
    for (alpm_list_t *i = added; i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        PackageChange c;
        // Who needs whom, for drawing the plan: dependencies met inside the plan, and a few already installed.
        for (alpm_list_t *d = alpm_pkg_get_depends(pkg); d; d = d->next) {
            char *dep = alpm_dep_compute_string(static_cast<alpm_depend_t *>(d->data));
            if (alpm_pkg_t *in = alpm_find_satisfier(added, dep); in && in != pkg) {
                const QString n = str(alpm_pkg_get_name(in));
                if (!c.needs.contains(n)) {
                    c.needs << n;
                }
            } else if (alpm_pkg_t *have = alpm_find_satisfier(alpm_db_get_pkgcache(local), dep);
                       have && c.needsInstalled.size() < 6) {
                const QString n = str(alpm_pkg_get_name(have));
                if (!c.needsInstalled.contains(n)) {
                    c.needsInstalled << n;
                }
            }
            free(dep);
        }
        c.name = str(alpm_pkg_get_name(pkg));
        c.version = str(alpm_pkg_get_version(pkg));
        c.repo = str(alpm_db_get_name(alpm_pkg_get_db(pkg)));
        c.downloadSize = alpm_pkg_download_size(pkg);
        c.installedSize = alpm_pkg_get_isize(pkg);
        newSize += c.installedSize;
        plan.downloadBytes += c.downloadSize;
        if (alpm_pkg_t *old = alpm_db_get_pkg(local, alpm_pkg_get_name(pkg))) {
            c.oldVersion = str(alpm_pkg_get_version(old));
            c.oldInstalledSize = alpm_pkg_get_isize(old);
            oldOfUpgraded += c.oldInstalledSize;
            plan.upgrade.append(c);
        } else {
            plan.install.append(c);
        }
    }
    for (alpm_list_t *i = alpm_trans_get_remove(h); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        plan.remove << str(alpm_pkg_get_name(pkg));
        removedSize += alpm_pkg_get_isize(pkg);
    }
    plan.installDeltaBytes = newSize - oldOfUpgraded - removedSize;
    plan.ok = true;
    return plan;
}

// Whether one of `deps` (provides, replaces or conflicts) is about the package `name`, whatever version it gives.
bool namesPackage(alpm_list_t *deps, const char *name)
{
    for (alpm_list_t *d = deps; d; d = d->next) {
        if (strcmp(static_cast<alpm_depend_t *>(d->data)->name, name) == 0) {
            return true;
        }
    }
    return false;
}

bool namesPackageAtAll(alpm_pkg_t *a, const char *name)
{
    return namesPackage(alpm_pkg_get_provides(a), name) || namesPackage(alpm_pkg_get_replaces(a), name) ||
           namesPackage(alpm_pkg_get_conflicts(a), name);
}

// Whether the installed version of `a` (if any) already named `name`: then the two have lived side by side so far, and
// the upgrade does not take over from it.
bool alreadyNamed(alpm_db_t *local, alpm_pkg_t *a, const char *name)
{
    alpm_pkg_t *old = alpm_db_get_pkg(local, alpm_pkg_get_name(a));
    return old && namesPackageAtAll(old, name);
}

// The package going in that takes over from the installed `name`: one that provides, replaces or conflicts with it.
// `newOnly`: and did not already do so in its installed version.
QString takenOverBy(alpm_handle_t *h, const char *name, bool newOnly)
{
    alpm_db_t *local = alpm_get_localdb(h);
    for (alpm_list_t *i = alpm_trans_get_add(h); i; i = i->next) {
        auto *a = static_cast<alpm_pkg_t *>(i->data);
        if (strcmp(alpm_pkg_get_name(a), name) != 0 && namesPackageAtAll(a, name) &&
            !(newOnly && alreadyNamed(local, a, name))) {
            return str(alpm_pkg_get_name(a));
        }
    }
    return {};
}

// Installed packages that the prepared transaction leaves in place although a package going in takes over from them
// (installed package -> the new one). Packages are merged, split or renamed with "replaces"/"conflicts" rules that
// carry a version bound; a distribution's own rebuild of the old package can have a higher version than the bound,
// and then pacman keeps the old package and stops on its files. An installed package counts when a new one:
//  - provides or replaces it by name, and it was installed as a dependency or the new one also conflicts with or
//    replaces it (a package the user chose is never offered for removal only because something provides its name);
//  - or conflicts with it by name, and everything that needs it is being taken over too (a helper package, like a
//    split-off "-common", that only the old package needed).
// Either way the rule must be new: an upgraded package that already named it before is not taking over now.
QHash<QString, QString> findTakeovers(alpm_handle_t *h, const QStringList &hold)
{
    QHash<QString, QString> by;
    alpm_db_t *local = alpm_get_localdb(h);
    alpm_list_t *added = alpm_trans_get_add(h);
    alpm_list_t *removing = alpm_trans_get_remove(h);
    QList<alpm_pkg_t *> rest; // installed, staying, not one going in under its own name
    for (alpm_list_t *i = alpm_db_get_pkgcache(local); i; i = i->next) {
        auto *l = static_cast<alpm_pkg_t *>(i->data);
        const char *name = alpm_pkg_get_name(l);
        if (!alpm_pkg_find(added, name) && !alpm_pkg_find(removing, name) && !hold.contains(str(name))) {
            rest.append(l);
        }
    }
    for (alpm_pkg_t *l : std::as_const(rest)) {
        const char *name = alpm_pkg_get_name(l);
        for (alpm_list_t *i = added; i; i = i->next) {
            auto *a = static_cast<alpm_pkg_t *>(i->data);
            if (alreadyNamed(local, a, name)) {
                continue;
            }
            const bool provides = namesPackage(alpm_pkg_get_provides(a), name);
            const bool replaces = namesPackage(alpm_pkg_get_replaces(a), name);
            const bool conflicts = namesPackage(alpm_pkg_get_conflicts(a), name);
            if ((provides || replaces) && (alpm_pkg_get_reason(l) == ALPM_PKG_REASON_DEPEND || replaces || conflicts)) {
                by.insert(str(name), str(alpm_pkg_get_name(a)));
                break;
            }
        }
    }
    for (bool grew = !by.isEmpty(); grew;) {
        grew = false;
        for (alpm_pkg_t *l : std::as_const(rest)) {
            const QString name = str(alpm_pkg_get_name(l));
            if (by.contains(name)) {
                continue;
            }
            const QString taker = takenOverBy(h, alpm_pkg_get_name(l), true);
            if (taker.isEmpty()) {
                continue;
            }
            alpm_list_t *needers = alpm_pkg_compute_requiredby(l);
            bool onlyTakenOver = needers != nullptr;
            for (alpm_list_t *n = needers; n && onlyTakenOver; n = n->next) {
                onlyTakenOver = by.contains(str(static_cast<const char *>(n->data)));
            }
            alpm_list_free_inner(needers, free);
            alpm_list_free(needers);
            if (onlyTakenOver) {
                by.insert(name, taker);
                grew = true;
            }
        }
    }
    return by;
}

// One read-only libalpm resolution: the system upgrade (if asked), `targets`, and `removals` taken out in the same
// transaction.
struct Prepared {
    QString error;                      // empty when it resolved
    Plan plan;                          // when it resolved; `remove` without the removals asked for
    QHash<QString, QString> candidates; // more installed packages a new one takes over from (see findTakeovers)
};

Prepared prepareOnce(alpm_handle_t *h, alpm_list_t *dbs, const QStringList &targets, bool sysupgrade,
                     const QStringList &removals, const QStringList &hold)
{
    Prepared out;
    if (alpm_trans_init(h, ALPM_TRANS_FLAG_NOLOCK) != 0) {
        out.error = QStringLiteral("Could not start the planner: %1").arg(str(alpm_strerror(alpm_errno(h))));
        return out;
    }
    if (sysupgrade) {
        alpm_sync_sysupgrade(h, 0);
    }
    out.error = queueTargets(h, dbs, targets);
    for (const QString &name : removals) {
        alpm_pkg_t *l = alpm_db_get_pkg(alpm_get_localdb(h), name.toUtf8().constData());
        if (out.error.isEmpty() && (!l || alpm_remove_pkg(h, l) != 0)) {
            out.error = QStringLiteral("Could not plan the removal of %1").arg(name);
        }
    }
    if (!out.error.isEmpty()) {
        alpm_trans_release(h);
        return out;
    }
    const QSet<QString> mayRemove(removals.begin(), removals.end());
    g_mayRemove = &mayRemove;
    alpm_list_t *data = nullptr;
    const int prepared = alpm_trans_prepare(h, &data);
    g_mayRemove = nullptr;
    if (prepared != 0) {
        const alpm_errno_t err = alpm_errno(h);
        out.error = failureText(h, data); // first: the lookups below reset libalpm's error number
        if (err == ALPM_ERR_CONFLICTING_DEPS) {
            // A new package conflicts with an installed one: taking that one out may be what resolves it.
            alpm_db_t *local = alpm_get_localdb(h);
            for (alpm_list_t *i = data; i; i = i->next) {
                auto *c = static_cast<alpm_conflict_t *>(i->data);
                for (alpm_pkg_t *p : {c->package1, c->package2}) {
                    alpm_pkg_t *other = p == c->package1 ? c->package2 : c->package1;
                    const QString name = str(alpm_pkg_get_name(p));
                    // Never one the user chose: that conflict is theirs to settle.
                    if (alpm_db_get_pkg(local, alpm_pkg_get_name(p)) == p &&
                        alpm_pkg_get_reason(p) == ALPM_PKG_REASON_DEPEND && !hold.contains(name) &&
                        !mayRemove.contains(name)) {
                        out.candidates.insert(name, str(alpm_pkg_get_name(other)));
                    }
                }
            }
        }
        freeTransData(err, data);
        alpm_trans_release(h);
        return out;
    }
    out.plan = readPlan(h, Plan());
    for (const QString &name : removals) {
        out.plan.remove.removeAll(name);
    }
    out.candidates = findTakeovers(h, hold);
    alpm_trans_release(h);
    return out;
}
} // namespace

QStringList Plan::names() const
{
    QStringList n;
    for (const PackageChange &c : install) {
        n << c.name;
    }
    for (const PackageChange &c : upgrade) {
        n << c.name;
    }
    return n;
}

bool loadFromPacmanConf(Context &ctx)
{
    const QString conf = ctx.confFile.isEmpty() ? QStringLiteral("/etc/pacman.conf") : ctx.confFile;
    const QStringList repos = confValues(conf, {QStringLiteral("--repo-list")});
    if (repos.isEmpty()) {
        return false;
    }
    ctx.architectures = confValues(conf, {QStringLiteral("Architecture")});
    ctx.ignorePkgs = confValues(conf, {QStringLiteral("IgnorePkg")});
    ctx.gpgDir = confValues(conf, {QStringLiteral("GPGDir")}).value(0);
    auto levelOf = [&conf](const QStringList &args, int inherited) {
        QStringList tokens;
        for (const QString &v : confValues(conf, args)) {
            tokens << v.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        }
        return parseSigLevel(tokens, inherited);
    };
    const int global =
        levelOf({QStringLiteral("SigLevel")}, ALPM_SIG_PACKAGE | ALPM_SIG_DATABASE_OPTIONAL | ALPM_SIG_DATABASE);
    ctx.localFileSigLevel = levelOf({QStringLiteral("LocalFileSigLevel")}, global);
    ctx.remoteFileSigLevel = levelOf({QStringLiteral("RemoteFileSigLevel")}, global);
    ctx.repos.clear();
    for (const QString &name : repos) {
        RepoSpec r;
        r.name = name;
        r.servers = confValues(conf, {QStringLiteral("--repo"), name, QStringLiteral("Server")});
        r.sigLevel = levelOf({QStringLiteral("--repo"), name, QStringLiteral("SigLevel")}, global);
        ctx.repos.append(r);
    }
    return true;
}

Plan planInstall(const Context &in, const QStringList &targets, SystemUpgrade upgrade)
{
    Plan plan;
    auto fail = [&](const QString &msg) {
        plan.error = msg;
        return plan;
    };
    if (targets.isEmpty() && upgrade == SystemUpgrade::No) {
        return fail(QStringLiteral("Nothing to install"));
    }
    for (const QString &t : targets) {
        if (!validPackageName(t)) {
            return fail(QStringLiteral("\"%1\" is not a valid package name").arg(t));
        }
    }
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        return fail(QStringLiteral("Could not read the pacman configuration"));
    }
    ScopedCtx scope(ctx, &plan.warnings);
    Handle handle(ctx, false);
    if (!handle.h) {
        return fail(handle.error);
    }
    // NOLOCK: this is a read-only look, exactly like `pacman -S --print`. For a system update, when a new package
    // takes over from installed ones that pacman would leave in place (see findTakeovers), it is tried again with
    // those removed in the same transaction; they are offered only if that resolves. (Only the update offers the
    // choice so far: an install plan says what pacman says.)
    const QStringList hold = ctx.confFile.isEmpty() ? QStringList() : holdPackages(ctx);
    const bool sysupgrade = upgrade == SystemUpgrade::Yes;
    const Prepared first = prepareOnce(handle.h, handle.syncDbs(), targets, sysupgrade, {}, hold);
    Prepared now = first;
    QStringList removals;
    QList<Plan::Takeover> takeovers;
    for (int round = 0; round < 5 && targets.isEmpty() && !now.candidates.isEmpty(); ++round) {
        for (auto it = now.candidates.cbegin(); it != now.candidates.cend(); ++it) {
            if (!removals.contains(it.key())) {
                removals << it.key();
                takeovers.append({it.key(), it.value()});
            }
        }
        now = prepareOnce(handle.h, handle.syncDbs(), targets, sysupgrade, removals, hold);
    }
    if (!removals.isEmpty() && (!now.error.isEmpty() || !now.candidates.isEmpty())) {
        now = first; // removing them does not resolve it: say what pacman says without them
        takeovers.clear();
    }
    if (!now.error.isEmpty()) {
        return fail(now.error);
    }
    const QStringList warnings = plan.warnings;
    plan = now.plan;
    plan.systemUpgrade = sysupgrade && !plan.upgrade.isEmpty();
    plan.warnings = warnings;
    std::sort(takeovers.begin(), takeovers.end(),
              [](const Plan::Takeover &a, const Plan::Takeover &b) { return a.package < b.package; });
    plan.takeovers = takeovers;

    // IgnorePkg keeps some packages at their old version while the rest moves on: say which, because that is how
    // a partial upgrade sneaks in.
    for (alpm_list_t *i = alpm_db_get_pkgcache(alpm_get_localdb(handle.h)); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        if (alpm_pkg_should_ignore(handle.h, pkg) && alpm_sync_get_new_version(pkg, handle.syncDbs())) {
            plan.heldBack << str(alpm_pkg_get_name(pkg));
        }
    }
    static const QRegularExpression rebootRe(
        QStringLiteral("^(linux(-[a-z0-9-]+)?|systemd|systemd-libs|glibc|nvidia(-[a-z0-9-]+)?|mesa|dbus|dbus-broker|"
                       "amd-ucode|intel-ucode)$"));
    for (const PackageChange &c : plan.upgrade) {
        plan.rebootAdvised = plan.rebootAdvised || rebootRe.match(c.name).hasMatch();
    }
    return plan;
}

Plan planUpgrade(const Context &ctx)
{
    return planInstall(ctx, {}, SystemUpgrade::Yes);
}

namespace
{
// A private copy of the pacman database folder: the installed-packages side is the real one (linked, never written),
// the sync side is its own, so it can be brought up to date without root.
bool preparePrivateDb(const Context &ctx, const QString &dir, QString *error)
{
    if (!QDir().mkpath(dir + QStringLiteral("/sync"))) {
        *error = QStringLiteral("Could not create %1").arg(dir);
        return false;
    }
    const QString local = dir + QStringLiteral("/local");
    const QString target = ctx.dbPath + QStringLiteral("/local");
    if (QFileInfo(local).symLinkTarget() != target) {
        QFile::remove(local);
        if (!QFile::link(target, local)) {
            *error = QStringLiteral("Could not link the installed-package database");
            return false;
        }
    }
    // Start from the system's lists so only what changed is downloaded, as checkupdates does.
    for (const QFileInfo &f : QDir(ctx.dbPath + QStringLiteral("/sync")).entryInfoList({QStringLiteral("*.db")})) {
        const QString mine = dir + QStringLiteral("/sync/") + f.fileName();
        if (!QFileInfo::exists(mine) || QFileInfo(mine).lastModified() < f.lastModified()) {
            QFile::remove(mine);
            if (QFile::copy(f.absoluteFilePath(), mine)) {
                // Keep the original date, like cp -a: libalpm decides what to download by comparing it with the
                // server's, and a copy dated "now" would look newer than anything the server has.
                QFile copy(mine);
                if (copy.open(QIODevice::ReadWrite)) {
                    copy.setFileTime(f.lastModified(), QFileDevice::FileModificationTime);
                }
            }
        }
    }
    return true;
}
} // namespace

Result refreshPrivateCopy(const Context &in, const QString &dir)
{
    Result r;
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        r.error = QStringLiteral("Could not read the pacman configuration");
        return r;
    }
    if (!preparePrivateDb(ctx, dir, &r.error)) {
        return r;
    }
    ctx.dbPath = dir;
    ScopedCtx scope(ctx, nullptr);
    // Not verified: this copy only decides what to LIST. Whatever is installed is fetched and verified again by the
    // privileged update, from the system's own lists.
    Handle handle(ctx, true, false);
    if (!handle.h) {
        r.error = handle.error;
        return r;
    }
    if (alpm_trans_init(handle.h, 0) != 0) {
        r.error = QStringLiteral("Could not take the lock on the private database copy");
        return r;
    }
    const int rc = alpm_db_update(handle.h, handle.syncDbs(), 0);
    alpm_trans_release(handle.h);
    if (rc < 0) {
        r.error = QStringLiteral("Could not download the newest package lists: %1")
                      .arg(str(alpm_strerror(alpm_errno(handle.h))));
        return r;
    }
    r.ok = true;
    return r;
}

Plan planUpgradeIn(const Context &in, const QString &dir)
{
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        Plan p;
        p.error = QStringLiteral("Could not read the pacman configuration");
        return p;
    }
    ctx.dbPath = dir;
    return planInstall(ctx, {}, SystemUpgrade::Yes);
}

Result refreshDatabases(const Context &in)
{
    Result r;
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        r.error = QStringLiteral("Could not read the pacman configuration");
        return r;
    }
    ScopedCtx scope(ctx, nullptr);
    Handle handle(ctx, true);
    if (!handle.h) {
        r.error = handle.error;
        return r;
    }
    // Like pacman -Sy: take the lock, then update every database.
    if (alpm_trans_init(handle.h, 0) != 0) {
        const bool busy = alpm_errno(handle.h) == ALPM_ERR_HANDLE_LOCK;
        r.busy = busy;
        r.error = busy ? QStringLiteral("Another package manager is running (%1)")
                             .arg(runningPackageManagers().join(QStringLiteral(", ")))
                       : QStringLiteral("Could not take the database lock");
        return r;
    }
    const int rc = alpm_db_update(handle.h, handle.syncDbs(), 0);
    alpm_trans_release(handle.h);
    if (rc < 0) {
        r.error =
            QStringLiteral("Refreshing the package databases failed: %1").arg(str(alpm_strerror(alpm_errno(handle.h))));
        return r;
    }
    r.ok = true;
    return r;
}

namespace
{
Result runTransaction(const Context &in, const QStringList &targets, const QStringList &expected, bool upgradeOnly,
                      const InstallOptions &options);
}

Result installPackages(const Context &in, const QStringList &targets, const QStringList &expected,
                       const InstallOptions &options)
{
    return runTransaction(in, targets, expected, false, options);
}

Result upgradeSystem(const Context &in, const QStringList &expected, const QStringList &takeOver)
{
    // Refuses to run without the list the user confirmed: an unattended full upgrade is not something to guess at.
    if (expected.isEmpty()) {
        Result r;
        r.error = QStringLiteral("There is no confirmed list of packages to upgrade");
        return r;
    }
    InstallOptions options;
    options.takeOver = takeOver;
    return runTransaction(in, {}, expected, true, options);
}

QString setAsideFolder(const Context &ctx)
{
    return QDir::cleanPath(ctx.root + QStringLiteral("/var/lib/wrangler/set-aside"));
}

FilesCheck filesInTheWay(const Context &in, const QStringList &packages)
{
    FilesCheck out;
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        return out;
    }
    // Every repository's file list must be there, or a package could be looked up in the wrong one.
    for (const RepoSpec &r : std::as_const(ctx.repos)) {
        if (!QFileInfo::exists(ctx.dbPath + QStringLiteral("/sync/") + r.name + QStringLiteral(".files"))) {
            return out;
        }
    }
    Handle handle(ctx, false, true, true);
    if (!handle.h) {
        return out;
    }
    alpm_db_t *local = alpm_get_localdb(handle.h);
    alpm_list_t *installed = alpm_db_get_pkgcache(local);
    const QString root = ctx.root.endsWith(QLatin1Char('/')) ? ctx.root : ctx.root + QLatin1Char('/');
    for (const QString &name : packages) {
        if (!validPackageName(name)) {
            continue;
        }
        const QByteArray n = name.toUtf8();
        alpm_pkg_t *pkg = nullptr;
        for (alpm_list_t *d = handle.syncDbs(); d && !pkg; d = d->next) {
            pkg = alpm_db_get_pkg(static_cast<alpm_db_t *>(d->data), n.constData());
        }
        if (!pkg) {
            continue;
        }
        alpm_pkg_t *have = alpm_db_get_pkg(local, n.constData());
        const alpm_filelist_t *files = alpm_pkg_get_files(pkg);
        for (size_t i = 0; files && i < files->count; ++i) {
            const char *rel = files->files[i].name;
            const size_t len = strlen(rel);
            if (len == 0 || rel[len - 1] == '/') {
                continue; // folders are shared freely
            }
            const QByteArray full = (root + str(rel)).toUtf8();
            struct stat st;
            if (lstat(full.constData(), &st) != 0 || S_ISDIR(st.st_mode)) {
                continue;
            }
            if (have && alpm_filelist_contains(alpm_pkg_get_files(have), rel)) {
                continue; // its own older version: an upgrade replaces it
            }
            bool owned = false;
            for (alpm_list_t *p = installed; p && !owned; p = p->next) {
                owned = alpm_filelist_contains(alpm_pkg_get_files(static_cast<alpm_pkg_t *>(p->data)), rel);
            }
            if (owned) {
                continue; // another package's file: a real conflict between packages, which pacman reports itself
            }
            out.files.append({name, QLatin1Char('/') + str(rel), qint64(st.st_size),
                              QDateTime::fromSecsSinceEpoch(st.st_mtim.tv_sec)});
        }
    }
    out.checked = true;
    return out;
}

namespace
{
enum class Fit {
    Exact,  // the plan must be exactly what the user saw
    Within, // the plan may be smaller (one of several targets on its own), never bigger
};

struct FileConflict {
    QString target, file, owner;
    bool filesystem = false;
};

struct Attempt {
    bool ok = false;
    bool busy = false;
    bool stale = false; // the plan is not what the user saw: nothing else may be tried
    QString error;
    QStringList names;
    QList<FileConflict> conflicts; // set when the commit stopped on files in the way
};

// One libalpm transaction: the system upgrade plus `targets`, checked against `expected`, then committed.
Attempt attempt(const Context &ctx, const QStringList &targets, const QStringList &expected, bool upgradeOnly, Fit fit,
                const QStringList &takeOver)
{
    Attempt a;
    g_xfer = Transfer(); // a fresh count for each transaction
    Handle handle(ctx, true);
    if (!handle.h) {
        a.error = handle.error;
        return a;
    }
    if (alpm_trans_init(handle.h, 0) != 0) {
        a.busy = alpm_errno(handle.h) == ALPM_ERR_HANDLE_LOCK;
        a.error =
            a.busy
                ? QStringLiteral("Another package manager is running (%1)")
                      .arg(runningPackageManagers().join(QStringLiteral(", ")))
                : QStringLiteral("Could not start the transaction: %1").arg(str(alpm_strerror(alpm_errno(handle.h))));
        return a;
    }
    // Never a partial upgrade: whatever is out of date is upgraded in the same transaction.
    alpm_sync_sysupgrade(handle.h, 0);
    const QString queued = queueTargets(handle.h, handle.syncDbs(), targets);
    if (!queued.isEmpty()) {
        alpm_trans_release(handle.h);
        a.error = queued;
        return a;
    }
    // Installed packages the user agreed a new one may take over from go out in the same transaction.
    const QStringList hold = ctx.confFile.isEmpty() ? QStringList() : holdPackages(ctx);
    for (const QString &name : takeOver) {
        alpm_pkg_t *l = alpm_db_get_pkg(alpm_get_localdb(handle.h), name.toUtf8().constData());
        const QString why =
            hold.contains(name) ? QStringLiteral("%1 is a HoldPkg in pacman.conf").arg(name)
            : !l                ? QStringLiteral("%1 is not installed").arg(name)
            : alpm_remove_pkg(handle.h, l) != 0
                ? QStringLiteral("%1 cannot be removed: %2").arg(name, str(alpm_strerror(alpm_errno(handle.h))))
                : QString();
        if (!why.isEmpty()) {
            alpm_trans_release(handle.h);
            a.stale = true;
            a.error = QStringLiteral("%1. Nothing was changed; review it again.").arg(why);
            return a;
        }
    }
    const QSet<QString> mayRemove(takeOver.begin(), takeOver.end());
    g_mayRemove = &mayRemove;
    alpm_list_t *data = nullptr;
    const int prepared = alpm_trans_prepare(handle.h, &data);
    g_mayRemove = nullptr;
    if (prepared != 0) {
        a.error = failureText(handle.h, data);
        freeTransData(alpm_errno(handle.h), data);
        alpm_trans_release(handle.h);
        return a;
    }
    const Plan now = readPlan(handle.h, Plan());
    {
        // Exactly the removals agreed to, each still taken over by a package going in: nothing else may go.
        const QSet<QString> removing(now.remove.begin(), now.remove.end());
        QStringList unjustified;
        for (const QString &name : takeOver) {
            if (takenOverBy(handle.h, name.toUtf8().constData(), false).isEmpty()) {
                unjustified << name;
            }
        }
        if (removing != mayRemove || !unjustified.isEmpty()) {
            alpm_trans_release(handle.h);
            a.stale = true;
            a.error = unjustified.isEmpty()
                          ? QStringLiteral("The update would remove packages you were not shown (%1). Nothing was "
                                           "changed; review it again.")
                                .arg((removing - mayRemove).values().join(QStringLiteral(", ")))
                          : QStringLiteral("Nothing in this update takes over from %1 any more, so it is not removed. "
                                           "Nothing was changed; review it again.")
                                .arg(unjustified.join(QStringLiteral(", ")));
            return a;
        }
        for (const QString &name : takeOver) {
            note(QStringLiteral("Removing %1: %2 takes over from it")
                     .arg(name, takenOverBy(handle.h, name.toUtf8().constData(), false)));
        }
    }
    {
        const QSet<QString> want(expected.begin(), expected.end());
        const QStringList nowNames = now.names();
        const QSet<QString> have(nowNames.begin(), nowNames.end());
        const bool fits = fit == Fit::Exact ? want == have : want.contains(have);
        if (!fits) {
            QStringList extra = (have - want).values(), missing = (want - have).values();
            extra.sort();
            missing.sort();
            alpm_trans_release(handle.h);
            a.stale = true;
            a.error = fit == Fit::Exact
                          ? QStringLiteral("The plan changed since the preview (extra: %1; no longer needed: %2). "
                                           "Nothing was changed; review it again.")
                                .arg(extra.isEmpty() ? QStringLiteral("none") : extra.join(QStringLiteral(", ")),
                                     missing.isEmpty() ? QStringLiteral("none") : missing.join(QStringLiteral(", ")))
                          : QStringLiteral("The plan changed since the preview (extra: %1). Nothing was changed; "
                                           "review it again.")
                                .arg(extra.join(QStringLiteral(", ")));
            return a;
        }
    }
    note(QStringLiteral("installing %1 package(s)").arg(now.install.size() + now.upgrade.size()));
    g_xfer.expected = now.downloadBytes; // so the download can be shown as a share of what is really coming
    g_xfer.phase = now.downloadBytes > 0 ? QStringLiteral("download") : QStringLiteral("verify");
    g_xfer.text = now.downloadBytes > 0 ? QStringLiteral("Starting the download")
                                        : QStringLiteral("Everything needed is already downloaded");
    emitStatus(true);
    if (alpm_trans_commit(handle.h, &data) != 0) {
        const alpm_errno_t err = alpm_errno(handle.h);
        if (err == ALPM_ERR_FILE_CONFLICTS) {
            for (alpm_list_t *i = data; i; i = i->next) {
                auto *c = static_cast<alpm_fileconflict_t *>(i->data);
                a.conflicts.append(
                    {str(c->target), str(c->file), str(c->ctarget), c->type == ALPM_FILECONFLICT_FILESYSTEM});
            }
        }
        a.error = QStringLiteral("The installation failed: %1").arg(failureText(handle.h, data));
        freeTransData(err, data);
        alpm_trans_release(handle.h);
        return a;
    }
    alpm_trans_release(handle.h);
    a.ok = true;
    a.names = now.names();
    return a;
}

// "/usr/lib/x" for a file pacman reported under `ctx.root`, or empty when it is not under it.
QString livePath(const Context &ctx, const QString &file)
{
    const QString root = QDir::cleanPath(ctx.root);
    const QString f = QDir::cleanPath(file);
    if (root == QLatin1String("/")) {
        return f;
    }
    return f.startsWith(root + QLatin1Char('/')) ? f.mid(root.size()) : QString();
}

// Moves one file, or the link itself for a symlink (never what it points to), keeping its permissions.
bool moveFile(const QString &from, const QString &to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    const QByteArray f = from.toUtf8(), t = to.toUtf8();
    if (::rename(f.constData(), t.constData()) == 0) {
        return true;
    }
    if (errno != EXDEV) {
        return false;
    }
    struct stat st;
    if (lstat(f.constData(), &st) != 0) {
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        char buf[4096];
        const ssize_t n = readlink(f.constData(), buf, sizeof buf - 1);
        if (n < 0) {
            return false;
        }
        buf[n] = '\0';
        return symlink(buf, t.constData()) == 0 && (unlink(f.constData()) == 0 || (unlink(t.constData()), false));
    }
    if (!QFile::copy(from, to)) {
        return false;
    }
    if (!QFile::remove(from)) {
        QFile::remove(to);
        return false;
    }
    return true;
}

using Moves = QList<QPair<QString, QString>>; // where it was, where it went

void putBack(const Moves &moved)
{
    for (auto it = moved.crbegin(); it != moved.crend(); ++it) {
        if (moveFile(it->second, it->first)) {
            note(QStringLiteral("Put back %1").arg(it->first));
        } else {
            note(QStringLiteral("Could not put back %1; it is at %2").arg(it->first, it->second));
        }
    }
}

// Moves the files in the way, all or none: each must be a file pacman reported as "exists in filesystem" with no
// package owning it, and one the user agreed to move. Returns why not, or empty.
QString setFilesAside(const Context &ctx, const QList<FileConflict> &conflicts, const QSet<QString> &allowed,
                      const QString &folder, Moves *moved)
{
    QStringList refused;
    QStringList files;
    for (const FileConflict &c : conflicts) {
        const QString live = livePath(ctx, c.file);
        const QFileInfo fi(c.file);
        if (!c.filesystem || !c.owner.isEmpty() || live.isEmpty() || !allowed.contains(live) ||
            (fi.isDir() && !fi.isSymLink())) {
            refused << (live.isEmpty() ? c.file : live);
        } else if (!files.contains(c.file)) {
            files << c.file;
        }
    }
    if (!refused.isEmpty()) {
        return QStringLiteral("not moved out of the way, because you did not agree to move %1")
            .arg(refused.join(QStringLiteral(", ")));
    }
    for (const QString &file : std::as_const(files)) {
        const QString to = folder + livePath(ctx, file);
        if (QFileInfo::exists(to) || QFileInfo(to).isSymLink() || !moveFile(file, to)) {
            putBack(*moved);
            moved->clear();
            return QStringLiteral("%1 could not be moved to %2").arg(livePath(ctx, file), to);
        }
        moved->append({file, to});
        note(QStringLiteral("Set aside %1 (moved to %2)").arg(livePath(ctx, file), to));
    }
    return {};
}

// An attempt that, when it stops on files in the way the user agreed to move, moves them and tries once more. If
// that fails too, the files are put back.
Attempt attemptMovingFiles(const Context &ctx, const QStringList &targets, const QStringList &expected,
                           bool upgradeOnly, Fit fit, const QStringList &takeOver, const QSet<QString> &allowed,
                           const QString &folder, Result &r)
{
    Attempt a = attempt(ctx, targets, expected, upgradeOnly, fit, takeOver);
    if (a.ok || a.conflicts.isEmpty() || allowed.isEmpty()) {
        return a;
    }
    Moves moved;
    const QString why = setFilesAside(ctx, a.conflicts, allowed, folder, &moved);
    if (!why.isEmpty()) {
        a.error += QStringLiteral(" (") + why + QLatin1Char(')');
        return a;
    }
    Attempt b = attempt(ctx, targets, expected, upgradeOnly, fit, takeOver);
    if (!b.ok) {
        putBack(moved);
        return b;
    }
    for (const auto &m : std::as_const(moved)) {
        r.setAside << QStringLiteral("%1 -> %2").arg(livePath(ctx, m.first), m.second);
    }
    return b;
}

Result runTransaction(const Context &in, const QStringList &targets, const QStringList &expected, bool upgradeOnly,
                      const InstallOptions &options)
{
    Result r;
    auto fail = [&](const QString &msg, bool busy = false) {
        r.error = msg;
        r.busy = busy;
        return r;
    };
    if ((targets.isEmpty() && !upgradeOnly) || targets.size() > 200) {
        return fail(QStringLiteral("Nothing to install, or too many targets"));
    }
    // Every change must be checked against the list the user saw; without one there is nothing to check.
    if (expected.isEmpty()) {
        return fail(QStringLiteral("There is no confirmed list of packages to install"));
    }
    for (const QString &t : targets) {
        if (!validPackageName(t)) {
            return fail(QStringLiteral("\"%1\" is not a valid package name").arg(t));
        }
    }
    if (options.takeOver.size() > 50) {
        return fail(QStringLiteral("Too many packages to remove"));
    }
    for (const QString &t : options.takeOver) {
        if (!validPackageName(t)) {
            return fail(QStringLiteral("\"%1\" is not a valid package name").arg(t));
        }
    }
    if (options.setAside.size() > 500) {
        return fail(QStringLiteral("Too many files to set aside"));
    }
    QSet<QString> allowed;
    for (const QString &p : options.setAside) {
        if (!p.startsWith(QLatin1Char('/')) || p.contains(QLatin1String("/../")) || p.endsWith(QLatin1String("/.."))) {
            return fail(QStringLiteral("\"%1\" is not a file that can be set aside").arg(p));
        }
        allowed.insert(QDir::cleanPath(p));
    }
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        return fail(QStringLiteral("Could not read the pacman configuration"));
    }
    QStringList warnings;
    ScopedCtx scope(ctx, &warnings);
    const QString folder = setAsideFolder(ctx) + QLatin1Char('/') +
                           QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const Attempt all =
        attemptMovingFiles(ctx, targets, expected, upgradeOnly, Fit::Exact, options.takeOver, allowed, folder, r);
    if (all.ok) {
        r.ok = true;
        r.affected = all.names;
        r.installedTargets = targets;
        return r;
    }
    if (all.busy || all.stale || !options.oneByOne || targets.size() < 2 || upgradeOnly) {
        return fail(all.error, all.busy);
    }
    // One that cannot be installed should not hold back the rest: each on its own, still within what the user saw.
    note(QStringLiteral("They could not be installed together (%1). Trying each one on its own.").arg(all.error));
    QStringList failed;
    for (const QString &t : targets) {
        note(QStringLiteral("── %1 ──").arg(t));
        const Attempt one =
            attemptMovingFiles(ctx, {t}, expected, false, Fit::Within, options.takeOver, allowed, folder, r);
        if (one.ok) {
            r.installedTargets << t;
            r.affected << one.names;
            continue;
        }
        note(one.error);
        failed << QStringLiteral("%1: %2").arg(t, one.error);
        if (one.busy || one.stale) {
            r.busy = one.busy;
            break; // the next one would meet the same
        }
    }
    r.affected.removeDuplicates();
    r.ok = failed.isEmpty();
    if (!r.ok) {
        r.error = QStringLiteral("%1 of %2 could not be installed. %3")
                      .arg(targets.size() - r.installedTargets.size())
                      .arg(targets.size())
                      .arg(failed.join(QStringLiteral("; ")));
    }
    return r;
}
} // namespace

DepState dependencyState(const Context &in, const QString &dependency)
{
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        return DepState::Missing;
    }
    Handle handle(ctx, false);
    if (!handle.h) {
        return DepState::Missing;
    }
    const QByteArray dep = dependency.toUtf8();
    if (alpm_find_satisfier(alpm_db_get_pkgcache(alpm_get_localdb(handle.h)), dep.constData())) {
        return DepState::Installed;
    }
    return alpm_find_dbs_satisfier(handle.h, handle.syncDbs(), dep.constData()) ? DepState::InRepo : DepState::Missing;
}

bool isInstalled(const Context &ctx, const QString &name)
{
    Handle handle(ctx, false);
    return handle.h && alpm_db_get_pkg(alpm_get_localdb(handle.h), name.toUtf8().constData());
}

QList<InstalledPackage> foreignPackages(const Context &in)
{
    QList<InstalledPackage> out;
    Context ctx = in;
    if (ctx.repos.isEmpty() && !loadFromPacmanConf(ctx)) {
        return out;
    }
    Handle handle(ctx, false);
    if (!handle.h) {
        return out;
    }
    for (alpm_list_t *i = alpm_db_get_pkgcache(alpm_get_localdb(handle.h)); i; i = i->next) {
        auto *pkg = static_cast<alpm_pkg_t *>(i->data);
        bool inRepo = false;
        for (alpm_list_t *d = handle.syncDbs(); d && !inRepo; d = d->next) {
            inRepo = alpm_db_get_pkg(static_cast<alpm_db_t *>(d->data), alpm_pkg_get_name(pkg)) != nullptr;
        }
        if (!inRepo) {
            out.append({str(alpm_pkg_get_name(pkg)), str(alpm_pkg_get_version(pkg))});
        }
    }
    return out;
}

int versionCompare(const QString &a, const QString &b)
{
    return alpm_pkg_vercmp(a.toUtf8().constData(), b.toUtf8().constData());
}
} // namespace Wrangler::Alpm

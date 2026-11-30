// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakOps.h"

#include <QHash>

#include <flatpak.h>

namespace Wrangler
{
namespace
{
QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QList<FlatpakInstallation *> installations()
{
    QList<FlatpakInstallation *> out;
    if (GPtrArray *sys = flatpak_get_system_installations(nullptr, nullptr)) {
        for (guint i = 0; i < sys->len; ++i) {
            out << FLATPAK_INSTALLATION(g_object_ref(g_ptr_array_index(sys, i)));
        }
        g_ptr_array_unref(sys);
    }
    if (FlatpakInstallation *user = flatpak_installation_new_user(nullptr, nullptr)) {
        out << user;
    }
    return out;
}

QString installationId(FlatpakInstallation *inst)
{
    return str(flatpak_installation_get_id(inst));
}

// libflatpak calls the default system installation "default"; users and the UI say "system".
bool sameInstallation(const QString &id, const QString &wanted)
{
    const auto norm = [](const QString &x) { return x == QLatin1String("default") ? QStringLiteral("system") : x; };
    return norm(id) == norm(wanted);
}

// Lets the job's Cancel button interrupt a running transaction, for as long as this object lives.
struct CancelScope {
    GCancellable *cancellable = g_cancellable_new();
    Job &job;
    explicit CancelScope(Job &j) : job(j)
    {
        GCancellable *c = cancellable;
        job.setCancelHandler([c] { g_cancellable_cancel(c); });
    }
    ~CancelScope()
    {
        job.setCancelHandler({});
        g_object_unref(cancellable);
    }
    CancelScope(const CancelScope &) = delete;
    CancelScope &operator=(const CancelScope &) = delete;
};

QString scopeOption(const QString &installation)
{
    if (installation == QLatin1String("user")) {
        return QStringLiteral("--user");
    }
    if (installation == QLatin1String("system") || installation == QLatin1String("default")) {
        return QStringLiteral("--system");
    }
    return QStringLiteral("--installation=") + installation;
}
} // namespace

FlatpakRefId FlatpakRefId::fromItemId(const QString &id)
{
    FlatpakRefId r;
    const QString ref = id.section(QLatin1Char('@'), 0, -2);
    r.installation = id.section(QLatin1Char('@'), -1);
    const QStringList parts = ref.split(QLatin1Char('/'));
    if (parts.size() == 4) {
        r.kind = parts[0];
        r.name = parts[1];
        r.arch = parts[2];
        r.branch = parts[3];
    }
    return r;
}

namespace FlatpakOps
{
QList<UnusedFlatpakRef> unusedRefs()
{
    QList<UnusedFlatpakRef> out;
    const QList<FlatpakInstallation *> insts = installations();
    for (FlatpakInstallation *inst : insts) {
        GError *err = nullptr;
        GPtrArray *refs = flatpak_installation_list_unused_refs(inst, nullptr, nullptr, &err);
        g_clear_error(&err);
        if (refs) {
            for (guint i = 0; i < refs->len; ++i) {
                FlatpakRef *ref = FLATPAK_REF(g_ptr_array_index(refs, i));
                UnusedFlatpakRef u;
                u.ref.kind = flatpak_ref_get_kind(ref) == FLATPAK_REF_KIND_APP ? QStringLiteral("app")
                                                                               : QStringLiteral("runtime");
                u.ref.name = str(flatpak_ref_get_name(ref));
                u.ref.arch = str(flatpak_ref_get_arch(ref));
                u.ref.branch = str(flatpak_ref_get_branch(ref));
                u.ref.installation = installationId(inst);
                u.title = u.ref.name;
                if (FlatpakInstalledRef *ir = flatpak_installation_get_installed_ref(
                        inst, flatpak_ref_get_kind(ref), flatpak_ref_get_name(ref), flatpak_ref_get_arch(ref),
                        flatpak_ref_get_branch(ref), nullptr, nullptr)) {
                    u.installedSize = qint64(flatpak_installed_ref_get_installed_size(ir));
                    g_object_unref(ir);
                }
                out.append(u);
            }
            g_ptr_array_unref(refs);
        }
    }
    for (FlatpakInstallation *inst : insts) {
        g_object_unref(inst);
    }
    return out;
}

QStringList commandLines(const QList<FlatpakRefId> &refs)
{
    QStringList out;
    for (const FlatpakRefId &r : refs) {
        out << QStringLiteral("flatpak uninstall %1 -y %2").arg(scopeOption(r.installation), r.full());
    }
    return out;
}

namespace
{
struct PlanState {
    FlatpakPlan *plan;
};

QString kindOfRef(const QString &ref)
{
    return ref.startsWith(QLatin1String("app/")) ? QStringLiteral("app") : QStringLiteral("runtime");
}

// Progress for a transaction that really runs: how much of everything it will download is done, and how fast.
struct RunStatus {
    Job *job = nullptr;
    qint64 total = 0;       // bytes the whole transaction will download
    qint64 doneBefore = 0;  // bytes of the operations already finished
    qint64 currentSize = 0; // download size of the operation in progress
    int count = 0, index = 0;
    RateTracker rate;
    QString ref;
};

gboolean onRunReady(FlatpakTransaction *t, gpointer data)
{
    auto *st = static_cast<RunStatus *>(data);
    GList *ops = flatpak_transaction_get_operations(t);
    for (GList *l = ops; l; l = l->next) {
        auto *op = static_cast<FlatpakTransactionOperation *>(l->data);
        const auto type = flatpak_transaction_operation_get_operation_type(op);
        if (type == FLATPAK_TRANSACTION_OPERATION_INSTALL || type == FLATPAK_TRANSACTION_OPERATION_UPDATE ||
            type == FLATPAK_TRANSACTION_OPERATION_INSTALL_BUNDLE) {
            st->total += qint64(flatpak_transaction_operation_get_download_size(op));
            ++st->count;
        }
    }
    g_list_free_full(ops, g_object_unref);
    return TRUE; // go ahead
}

void onProgressChanged(FlatpakTransactionProgress *p, gpointer data)
{
    auto *st = static_cast<RunStatus *>(data);
    const int pct = flatpak_transaction_progress_get_progress(p);
    const qint64 sent = qint64(flatpak_transaction_progress_get_bytes_transferred(p));
    char *status = flatpak_transaction_progress_get_status(p);
    const qint64 current = sent > 0 ? sent : st->currentSize * pct / 100;
    const qint64 done = st->total > 0 ? qMin(st->total, st->doneBefore + current) : -1;
    const double rate = done >= 0 ? st->rate.update(done) : 0;
    st->job->reportStatus(
        {{QStringLiteral("phase"),
          flatpak_transaction_progress_get_is_estimating(p) ? QStringLiteral("prepare") : QStringLiteral("download")},
         {QStringLiteral("text"), QStringLiteral("%1: %2").arg(st->ref, str(status))},
         {QStringLiteral("done"), double(done)},
         {QStringLiteral("total"), double(st->total > 0 ? st->total : -1)},
         {QStringLiteral("rate"), rate},
         {QStringLiteral("step"), st->index},
         {QStringLiteral("steps"), st->count},
         {QStringLiteral("percent"), st->total > 0 ? int(done * 100 / st->total) : pct}});
    if (st->total > 0) {
        st->job->reportProgress(int(done * 100 / st->total));
    }
    g_free(status);
}

void onNewOperation(FlatpakTransaction *, FlatpakTransactionOperation *op, FlatpakTransactionProgress *progress,
                    gpointer data)
{
    auto *st = static_cast<RunStatus *>(data);
    if (st->index > 0) {
        st->doneBefore += st->currentSize;
    }
    ++st->index;
    st->currentSize = qint64(flatpak_transaction_operation_get_download_size(op));
    // A friendly name: "org.kde.krita" from "app/org.kde.krita/x86_64/stable".
    st->ref = str(flatpak_transaction_operation_get_ref(op)).section(QLatin1Char('/'), 1, 1);
    g_signal_connect(progress, "changed", G_CALLBACK(onProgressChanged), st);
    onProgressChanged(progress, st);
}

void watchProgress(FlatpakTransaction *t, RunStatus *st)
{
    g_signal_connect(t, "ready", G_CALLBACK(onRunReady), st);
    g_signal_connect(t, "new-operation", G_CALLBACK(onNewOperation), st);
}

gboolean onReady(FlatpakTransaction *t, gpointer data)
{
    auto *st = static_cast<PlanState *>(data);
    // The list and its operations belong to us (transfer full).
    GList *ops = flatpak_transaction_get_operations(t);
    for (GList *l = ops; l; l = l->next) {
        auto *op = static_cast<FlatpakTransactionOperation *>(l->data);
        FlatpakOperation o;
        o.ref = str(flatpak_transaction_operation_get_ref(op));
        o.kind = kindOfRef(o.ref);
        switch (flatpak_transaction_operation_get_operation_type(op)) {
        case FLATPAK_TRANSACTION_OPERATION_INSTALL:
        case FLATPAK_TRANSACTION_OPERATION_INSTALL_BUNDLE:
            o.type = QStringLiteral("install");
            break;
        case FLATPAK_TRANSACTION_OPERATION_UPDATE:
            o.type = QStringLiteral("update");
            break;
        case FLATPAK_TRANSACTION_OPERATION_UNINSTALL:
            o.type = QStringLiteral("uninstall");
            break;
        default:
            o.type = QStringLiteral("other");
            break;
        }
        o.downloadSize = qint64(flatpak_transaction_operation_get_download_size(op));
        o.installedSize = qint64(flatpak_transaction_operation_get_installed_size(op));
        st->plan->operations.append(o);
        st->plan->downloadBytes += o.downloadSize;
        st->plan->installDeltaBytes += o.type == QLatin1String("uninstall") ? -o.installedSize : o.installedSize;
        if (o.kind == QLatin1String("app") && o.type == QLatin1String("install")) {
            if (GKeyFile *kf = flatpak_transaction_operation_get_metadata(op)) {
                gsize len = 0;
                char *data = g_key_file_to_data(kf, &len, nullptr);
                st->plan->metadata = QString::fromUtf8(data, int(len));
                st->plan->permissions = FlatpakOps::describePermissions(st->plan->metadata);
                g_free(data);
            }
        }
    }
    g_list_free_full(ops, g_object_unref);
    return FALSE; // enough to know what would happen; do not commit
}
} // namespace

QStringList describePermissions(const QString &metadata)
{
    QStringList out;
    bool inContext = false;
    QHash<QString, QStringList> kv;
    for (const QString &line : metadata.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (t.startsWith(QLatin1Char('['))) {
            inContext = t == QLatin1String("[Context]");
        } else if (inContext && t.contains(QLatin1Char('='))) {
            kv[t.section(QLatin1Char('='), 0, 0)] =
                t.section(QLatin1Char('='), 1).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        }
    }
    const QStringList shared = kv.value(QStringLiteral("shared")), sockets = kv.value(QStringLiteral("sockets")),
                      devices = kv.value(QStringLiteral("devices")), fs = kv.value(QStringLiteral("filesystems"));
    if (shared.contains(QLatin1String("network"))) {
        out << QObject::tr("Network access");
    }
    if (devices.contains(QLatin1String("all"))) {
        out << QObject::tr("All devices");
    } else if (devices.contains(QLatin1String("dri"))) {
        out << QObject::tr("Graphics acceleration");
    }
    if (sockets.contains(QLatin1String("x11")) && !sockets.contains(QLatin1String("fallback-x11"))) {
        out << QObject::tr("Display via X11 (weaker isolation than Wayland)");
    }
    if (sockets.contains(QLatin1String("pulseaudio"))) {
        out << QObject::tr("Audio");
    }
    if (sockets.contains(QLatin1String("system-bus")) || sockets.contains(QLatin1String("session-bus"))) {
        out << QObject::tr("Full D-Bus access");
    }
    for (const QString &f : fs) {
        if (f == QLatin1String("host") || f == QLatin1String("host-os") || f == QLatin1String("host-etc")) {
            out << QObject::tr("The whole file system (%1)").arg(f);
        } else if (f == QLatin1String("home")) {
            out << QObject::tr("Your whole home folder");
        } else if (f.startsWith(QLatin1String("xdg-")) || f.startsWith(QLatin1Char('/')) ||
                   f.startsWith(QLatin1Char('~'))) {
            out << QObject::tr("Folder: %1").arg(f);
        }
    }
    if (out.isEmpty()) {
        out << QObject::tr("No special permissions");
    }
    return out;
}

QString installCommandLine(const QString &installation, const QString &remote, const QString &ref)
{
    return QStringLiteral("flatpak install %1 -y %2 %3").arg(scopeOption(installation), remote, ref);
}

QStringList updateCommandLines(const QList<FlatpakRefId> &refs)
{
    QStringList out;
    for (const FlatpakRefId &r : refs) {
        out << QStringLiteral("flatpak update %1 -y %2").arg(scopeOption(r.installation), r.full());
    }
    return out;
}

FlatpakUpdates pendingUpdates()
{
    FlatpakUpdates result;
    result.ok = true;
    const QList<FlatpakInstallation *> insts = installations();
    for (FlatpakInstallation *inst : insts) {
        GError *err = nullptr;
        GPtrArray *refs = flatpak_installation_list_installed_refs_for_update(inst, nullptr, &err);
        g_clear_error(&err);
        if (!refs || refs->len == 0) {
            if (refs) {
                g_ptr_array_unref(refs);
            }
            continue;
        }
        FlatpakTransaction *t = flatpak_transaction_new_for_installation(inst, nullptr, &err);
        if (t) {
            flatpak_transaction_set_no_interaction(t, TRUE);
            FlatpakPlan plan;
            PlanState st{&plan};
            g_signal_connect(t, "ready", G_CALLBACK(onReady), &st);
            for (guint i = 0; i < refs->len; ++i) {
                FlatpakRef *ref = FLATPAK_REF(g_ptr_array_index(refs, i));
                char *full = flatpak_ref_format_ref(ref);
                flatpak_transaction_add_update(t, full, nullptr, nullptr, &err);
                g_clear_error(&err);
                g_free(full);
            }
            const bool ran = flatpak_transaction_run(t, nullptr, &err);
            const bool aborted = err && g_error_matches(err, FLATPAK_ERROR, FLATPAK_ERROR_ABORTED);
            if (aborted || ran) {
                const QString instId =
                    installationId(inst) == QLatin1String("default") ? QStringLiteral("system") : installationId(inst);
                for (const FlatpakOperation &o : plan.operations) {
                    result.entries.append({o, instId, o.kind == QLatin1String("app")});
                    result.downloadBytes += o.downloadSize;
                }
            } else {
                result.error = QObject::tr("Could not check %1 for updates: %2")
                                   .arg(installationId(inst), str(err ? err->message : nullptr));
            }
            g_clear_error(&err);
            g_object_unref(t);
        }
        g_ptr_array_unref(refs);
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return result;
}

JobOutcome update(const QList<FlatpakRefId> &refs, Job &job)
{
    if (refs.isEmpty()) {
        return {false, QObject::tr("Nothing to update")};
    }
    const QList<FlatpakInstallation *> insts = installations();
    QHash<QString, QList<FlatpakRefId>> grouped;
    for (const FlatpakRefId &r : refs) {
        grouped[r.installation == QLatin1String("default") ? QStringLiteral("system") : r.installation].append(r);
    }
    JobOutcome outcome{true, QObject::tr("Updated %1 Flatpak items").arg(refs.size())};
    for (auto it = grouped.cbegin(); it != grouped.cend() && outcome.ok; ++it) {
        FlatpakInstallation *inst = nullptr;
        for (FlatpakInstallation *i : insts) {
            if (sameInstallation(installationId(i), it.key())) {
                inst = i;
            }
        }
        if (!inst) {
            outcome = {false, QObject::tr("The Flatpak installation \"%1\" was not found").arg(it.key())};
            break;
        }
        GError *err = nullptr;
        FlatpakTransaction *t = flatpak_transaction_new_for_installation(inst, nullptr, &err);
        if (!t) {
            outcome = {false,
                       QObject::tr("Could not start a Flatpak transaction: %1").arg(str(err ? err->message : nullptr))};
            g_clear_error(&err);
            break;
        }
        for (const FlatpakRefId &r : it.value()) {
            job.log(QObject::tr("updating %1").arg(r.full()));
            flatpak_transaction_add_update(t, r.full().toUtf8().constData(), nullptr, nullptr, &err);
            g_clear_error(&err);
        }
        RunStatus status;
        status.job = &job;
        watchProgress(t, &status);
        CancelScope cancel(job);
        if (!flatpak_transaction_run(t, cancel.cancellable, &err)) {
            outcome =
                job.cancelRequested()
                    ? JobOutcome{false, QObject::tr("Cancelled")}
                    : JobOutcome{false, QObject::tr("The update failed: %1").arg(str(err ? err->message : nullptr))};
            g_clear_error(&err);
        }
        g_object_unref(t);
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return outcome;
}

QString installationForRemote(const QString &remote)
{
    QString found = QStringLiteral("system");
    const QList<FlatpakInstallation *> insts = installations();
    bool have = false;
    for (FlatpakInstallation *i : insts) {
        if (!have) {
            if (FlatpakRemote *r =
                    flatpak_installation_get_remote_by_name(i, remote.toUtf8().constData(), nullptr, nullptr)) {
                const QString id = installationId(i);
                found = id == QLatin1String("default") ? QStringLiteral("system") : id;
                have = true;
                g_object_unref(r);
            }
        }
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return found;
}

FlatpakPlan planInstall(const QString &installation, const QString &remote, const QString &ref)
{
    FlatpakPlan plan;
    const QList<FlatpakInstallation *> insts = installations();
    FlatpakInstallation *inst = nullptr;
    for (FlatpakInstallation *i : insts) {
        if (sameInstallation(installationId(i), installation)) {
            inst = i;
        }
    }
    if (!inst) {
        plan.error = QObject::tr("The Flatpak installation \"%1\" was not found").arg(installation);
    } else {
        GError *err = nullptr;
        FlatpakTransaction *t = flatpak_transaction_new_for_installation(inst, nullptr, &err);
        if (!t) {
            plan.error =
                QObject::tr("Could not start a Flatpak transaction: %1").arg(str(err ? err->message : nullptr));
        } else {
            flatpak_transaction_set_no_interaction(t, TRUE);
            PlanState st{&plan};
            g_signal_connect(t, "ready", G_CALLBACK(onReady), &st);
            if (!flatpak_transaction_add_install(t, remote.toUtf8().constData(), ref.toUtf8().constData(), nullptr,
                                                 &err)) {
                plan.error = QObject::tr("Could not look up %1: %2").arg(ref, str(err ? err->message : nullptr));
                g_clear_error(&err);
            } else {
                // `ready` returns FALSE, so run() reports an abort once the list is known: that is the success case.
                const bool ok = flatpak_transaction_run(t, nullptr, &err);
                const bool aborted = err && g_error_matches(err, FLATPAK_ERROR, FLATPAK_ERROR_ABORTED);
                if (!plan.operations.isEmpty() && (aborted || ok)) {
                    plan.ok = true;
                } else {
                    plan.error = QObject::tr("Flatpak could not work out the install: %1")
                                     .arg(str(err ? err->message : nullptr));
                }
                g_clear_error(&err);
            }
            g_object_unref(t);
        }
        g_clear_error(&err);
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return plan;
}

JobOutcome install(const QString &installation, const QString &remote, const QString &ref, Job &job)
{
    const QList<FlatpakInstallation *> insts = installations();
    FlatpakInstallation *inst = nullptr;
    for (FlatpakInstallation *i : insts) {
        if (sameInstallation(installationId(i), installation)) {
            inst = i;
        }
    }
    JobOutcome outcome{true, QObject::tr("Installed %1").arg(ref)};
    if (!inst) {
        outcome = {false, QObject::tr("The Flatpak installation \"%1\" was not found").arg(installation)};
    } else {
        GError *err = nullptr;
        FlatpakTransaction *t = flatpak_transaction_new_for_installation(inst, nullptr, &err);
        if (!t) {
            outcome = {false,
                       QObject::tr("Could not start a Flatpak transaction: %1").arg(str(err ? err->message : nullptr))};
        } else {
            job.log(QObject::tr("installing %1 from %2").arg(ref, remote));
            RunStatus status;
            status.job = &job;
            watchProgress(t, &status);
            CancelScope cancel(job);
            if (!flatpak_transaction_add_install(t, remote.toUtf8().constData(), ref.toUtf8().constData(), nullptr,
                                                 &err) ||
                !flatpak_transaction_run(t, cancel.cancellable, &err)) {
                outcome =
                    job.cancelRequested()
                        ? JobOutcome{false, QObject::tr("Cancelled")}
                        : JobOutcome{false,
                                     QObject::tr("The install failed: %1").arg(str(err ? err->message : nullptr))};
            }
            g_object_unref(t);
        }
        g_clear_error(&err);
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return outcome;
}

JobOutcome uninstall(const QList<FlatpakRefId> &refs, Job &job)
{
    if (refs.isEmpty()) {
        return {false, QObject::tr("Nothing to uninstall")};
    }
    const QList<FlatpakInstallation *> insts = installations();
    QHash<QString, FlatpakInstallation *> byId;
    for (FlatpakInstallation *i : insts) {
        byId.insert(installationId(i), i);
    }
    QHash<QString, QList<FlatpakRefId>> grouped;
    for (const FlatpakRefId &r : refs) {
        grouped[r.installation].append(r);
    }

    JobOutcome outcome{true, QObject::tr("Uninstalled %1 Flatpak items").arg(refs.size())};
    int done = 0;
    for (auto it = grouped.cbegin(); it != grouped.cend() && outcome.ok; ++it) {
        FlatpakInstallation *inst = byId.value(it.key());
        if (!inst) {
            outcome = {false, QObject::tr("The Flatpak installation \"%1\" was not found").arg(it.key())};
            break;
        }
        GError *err = nullptr;
        FlatpakTransaction *t = flatpak_transaction_new_for_installation(inst, nullptr, &err);
        if (!t) {
            outcome = {false,
                       QObject::tr("Could not start a Flatpak transaction: %1").arg(str(err ? err->message : nullptr))};
            g_clear_error(&err);
            break;
        }
        for (const FlatpakRefId &r : it.value()) {
            if (!flatpak_transaction_add_uninstall(t, r.full().toUtf8().constData(), &err)) {
                outcome = {false, QObject::tr("Could not queue %1: %2").arg(r.name, str(err ? err->message : nullptr))};
                g_clear_error(&err);
                break;
            }
            job.log(QObject::tr("uninstalling %1").arg(r.full()));
        }
        if (outcome.ok) {
            CancelScope cancel(job);
            if (!flatpak_transaction_run(t, cancel.cancellable, &err)) {
                outcome =
                    job.cancelRequested()
                        ? JobOutcome{false, QObject::tr("Cancelled")}
                        : JobOutcome{false,
                                     QObject::tr("The uninstall failed: %1").arg(str(err ? err->message : nullptr))};
                g_clear_error(&err);
            }
        }
        g_object_unref(t);
        done += it.value().size();
        job.reportProgress(done * 100 / int(refs.size()));
    }
    for (FlatpakInstallation *i : insts) {
        g_object_unref(i);
    }
    return outcome;
}
} // namespace FlatpakOps
} // namespace Wrangler

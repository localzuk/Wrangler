// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/flatpak/FlatpakBackend.h"

#include "categorise/DesktopFile.h"
#include "model/IconSource.h"

#include <QDir>
#include <QDirIterator>
#include <QFuture>
#include <QHash>
#include <QtConcurrent>

#include <flatpak.h>

namespace Wrangler
{
namespace
{
QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

struct Pending {
    QString from;
    QString installId;
    QString targetKey; // "runtime/name/arch/branch"
    EdgeType type;
    bool reverse; // true: edge goes target -> from (extension of target)
};
} // namespace

Inventory FlatpakBackend::readInventory() const
{
    Inventory inv;
    QList<FlatpakInstallation *> installs;

    GPtrArray *sys = flatpak_get_system_installations(nullptr, nullptr);
    if (sys) {
        for (guint i = 0; i < sys->len; ++i) {
            installs << FLATPAK_INSTALLATION(g_object_ref(g_ptr_array_index(sys, i)));
        }
        g_ptr_array_unref(sys);
    }
    if (FlatpakInstallation *user = flatpak_installation_new_user(nullptr, nullptr)) {
        installs << user;
    }

    QHash<QString, QStringList> idsByKey; // "kind/name/arch/branch" -> item ids (one per installation)
    QList<Pending> pending;

    for (FlatpakInstallation *inst : std::as_const(installs)) {
        const QString instId = str(flatpak_installation_get_id(inst));
        const QString instLabel = instId == QLatin1String("user") ? QStringLiteral("user") : QStringLiteral("system");
        GPtrArray *refs = flatpak_installation_list_installed_refs(inst, nullptr, nullptr);
        if (!refs) {
            continue;
        }
        for (guint i = 0; i < refs->len; ++i) {
            auto *iref = FLATPAK_INSTALLED_REF(g_ptr_array_index(refs, i));
            FlatpakRef *ref = FLATPAK_REF(iref);
            const bool isApp = flatpak_ref_get_kind(ref) == FLATPAK_REF_KIND_APP;
            const QString name = str(flatpak_ref_get_name(ref));
            // Same set `flatpak list` shows by default: hide locale/debug/sources extensions.
            if (name.endsWith(QLatin1String(".Locale")) || name.endsWith(QLatin1String(".Debug")) ||
                name.endsWith(QLatin1String(".Sources"))) {
                continue;
            }
            const QString key = QStringLiteral("%1/%2/%3/%4")
                                    .arg(isApp ? QStringLiteral("app") : QStringLiteral("runtime"), name,
                                         str(flatpak_ref_get_arch(ref)), str(flatpak_ref_get_branch(ref)));

            Item item;
            item.ref = {Source::Flatpak, key + QLatin1Char('@') + instId};
            const QString title = str(flatpak_installed_ref_get_appdata_name(iref));
            item.name = title.isEmpty() ? name : title;
            const QString appVer = str(flatpak_installed_ref_get_appdata_version(iref));
            item.version = appVer.isEmpty() ? str(flatpak_ref_get_branch(ref)) : appVer;
            item.summary = str(flatpak_installed_ref_get_appdata_summary(iref));
            item.installedSize = qint64(flatpak_installed_ref_get_installed_size(iref));
            item.kind = isApp ? Kind::Application : Kind::Runtime;
            item.explicitlyInstalled = isApp;
            item.origin = QStringLiteral("%1 (%2)").arg(str(flatpak_installed_ref_get_origin(iref)), instLabel);
            item.path = str(flatpak_installed_ref_get_deploy_dir(iref));
            if (isApp) {
                item.appstreamId = name;
                const DesktopInfo d =
                    parseDesktopFile(QStringLiteral("%1/files/share/applications/%2.desktop").arg(item.path, name));
                item.icon = IconSource::forFlatpak(item.path, d.icon.isEmpty() ? name : d.icon);
                if (item.icon.isEmpty() && d.icon != name) {
                    item.icon = IconSource::forFlatpak(item.path, name);
                }
                if (d.valid) {
                    item.hasDesktopEntry = !d.noDisplay;
                    item.terminalApp = d.terminal;
                    item.desktopCategories = d.categories;
                }
            }
            idsByKey[key] << item.ref.id;

            // Metadata: runtime= for apps, ExtensionOf for extensions.
            GError *err = nullptr;
            GBytes *meta = flatpak_installed_ref_load_metadata(iref, nullptr, &err);
            g_clear_error(&err);
            if (meta) {
                gsize len = 0;
                const char *data = static_cast<const char *>(g_bytes_get_data(meta, &len));
                GKeyFile *kf = g_key_file_new();
                if (g_key_file_load_from_data(kf, data, len, G_KEY_FILE_NONE, nullptr)) {
                    for (const char *group : {"Application", "Runtime"}) {
                        if (char *rt = g_key_file_get_string(kf, group, "runtime", nullptr)) {
                            pending.append({item.ref.id, instId, QStringLiteral("runtime/") + str(rt),
                                            EdgeType::FlatpakRuntime, false});
                            g_free(rt);
                        }
                    }
                    if (char *parent = g_key_file_get_string(kf, "ExtensionOf", "ref", nullptr)) {
                        pending.append({item.ref.id, instId, str(parent), EdgeType::FlatpakExtension, true});
                        g_free(parent);
                    }
                }
                g_key_file_free(kf);
                g_bytes_unref(meta);
            }
            inv.items.append(item);
        }
        g_ptr_array_unref(refs);
    }

    for (const Pending &p : std::as_const(pending)) {
        const QStringList targets = idsByKey.value(p.targetKey);
        if (targets.isEmpty()) {
            continue;
        }
        QString target = targets.first();
        for (const QString &t : targets) {
            if (t.endsWith(QLatin1Char('@') + p.installId)) {
                target = t;
            }
        }
        Edge e;
        e.type = p.type;
        if (p.reverse) {
            e.from = {Source::Flatpak, target};
            e.to = {Source::Flatpak, p.from};
        } else {
            e.from = {Source::Flatpak, p.from};
            e.to = {Source::Flatpak, target};
        }
        inv.edges.append(e);
    }

    for (FlatpakInstallation *inst : std::as_const(installs)) {
        g_object_unref(inst);
    }
    return inv;
}

QFuture<Inventory> FlatpakBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> FlatpakBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> FlatpakBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> FlatpakBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> FlatpakBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *FlatpakBackend::execute(const InstallPlan &)
{
    return nullptr;
}

QStringList FlatpakBackend::files(const Item &item) const
{
    QStringList out;
    const QString base = item.path + QStringLiteral("/files");
    QDirIterator it(base, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    const QDir dir(base);
    while (it.hasNext() && out.size() < 20000) {
        out << QLatin1Char('/') + dir.relativeFilePath(it.next());
    }
    out.sort();
    return out;
}
} // namespace Wrangler

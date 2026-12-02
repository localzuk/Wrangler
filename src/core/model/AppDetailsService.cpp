// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/AppDetailsService.h"

#include "backends/flatpak/FlatpakPermissions.h"
#include "catalog/CatalogService.h"
#include "catalog/SnapCatalog.h"
#include "model/Preferences.h"

#include <QFutureWatcher>
#include <QtConcurrent>

namespace Wrangler
{
AppDetailsService::AppDetailsService(CatalogService *catalog, Preferences *prefs, QObject *parent)
    : QObject(parent), m_catalog(catalog), m_prefs(prefs)
{
    if (m_catalog) {
        const QString path = m_catalog->index().path();
        m_details = [path](const QString &id, bool preferFlatpak) {
            return CatalogIndex(path).details(id, preferFlatpak);
        };
        // A rebuilt index may know more (or less): ask it again.
        connect(m_catalog, &CatalogService::rebuilt, this, [this] { m_cache.clear(); });
    }
    m_permissions = [](const QString &itemId) { return FlatpakPermissions::installedPermissions(itemId); };
    m_snap = [](const QString &name) { return snapDetails(QStringLiteral("/run/snapd.socket"), name); };
    if (m_prefs) {
        m_screenshotsWereAllowed = m_prefs->fetchScreenshots();
        connect(m_prefs, &Preferences::changed, this, [this] {
            if (m_screenshotsWereAllowed != m_prefs->fetchScreenshots()) {
                m_screenshotsWereAllowed = m_prefs->fetchScreenshots();
                Q_EMIT screenshotsAllowedChanged();
            }
        });
    }
}

bool AppDetailsService::screenshotsAllowed() const
{
    return !m_prefs || m_prefs->fetchScreenshots();
}

void AppDetailsService::request(const QString &key, const QString &appstreamId, bool preferFlatpak,
                                const QString &flatpakItemId, const QString &snapName)
{
    const QString cacheKey = appstreamId + QLatin1Char('|') + QString::number(int(preferFlatpak)) + QLatin1Char('|') +
                             flatpakItemId + QLatin1Char('|') + snapName;
    const auto cached = m_cache.constFind(cacheKey);
    if (cached != m_cache.constEnd()) {
        Q_EMIT detailsReady(key, *cached);
        return;
    }
    auto *w = new QFutureWatcher<QVariantMap>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, key, cacheKey] {
        w->deleteLater();
        const QVariantMap answer = w->result();
        m_cache.insert(cacheKey, answer);
        Q_EMIT detailsReady(key, answer);
    });
    w->setFuture(m_work.track(QtConcurrent::run([details = m_details, permissions = m_permissions, snap = m_snap,
                                                 appstreamId, preferFlatpak, flatpakItemId, snapName] {
        AppDetails found = details && !appstreamId.isEmpty() ? details(appstreamId, preferFlatpak) : AppDetails();
        if (found.isEmpty() && snap && !snapName.isEmpty()) {
            found = snap(snapName);
            found.appstreamId = appstreamId;
        }
        QVariantMap out = found.toVariant();
        if (!flatpakItemId.isEmpty() && permissions) {
            const QString metadata = permissions(flatpakItemId);
            out.insert(QStringLiteral("permissionsKnown"), !metadata.trimmed().isEmpty());
            out.insert(QStringLiteral("permissions"),
                       FlatpakPermissions::toVariant(FlatpakPermissions::describe(metadata)));
        }
        return out;
    })));
}
} // namespace Wrangler

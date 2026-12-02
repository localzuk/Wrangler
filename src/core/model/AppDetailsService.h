// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/AppDetails.h"
#include "jobs/PendingWork.h"

#include <QHash>
#include <QObject>
#include <QVariantMap>

#include <functional>

namespace Wrangler
{
class CatalogService;
class Preferences;

// The long description, screenshots and links an app page shows, and for an installed Flatpak what its sandbox lets
// it do. Everything is read on a worker thread and answered by signal; answers are remembered for the session.
class AppDetailsService : public QObject
{
    Q_OBJECT
    // May screenshots be downloaded? (Settings: "Show screenshots".) When false, pages show none and fetch nothing.
    Q_PROPERTY(bool screenshotsAllowed READ screenshotsAllowed NOTIFY screenshotsAllowedChanged)
  public:
    AppDetailsService(CatalogService *catalog, Preferences *prefs, QObject *parent = nullptr);

    // Where the details and the permissions come from. By default the catalogue index and `flatpak info`; the fake
    // backend and tests answer for themselves.
    using DetailsSource = std::function<AppDetails(const QString &appstreamId, bool preferFlatpak)>;
    using PermissionsSource = std::function<QString(const QString &flatpakItemId)>;
    // A snap's page from the Snap store (through snapd), used when the catalogue has nothing for the app.
    using SnapSource = std::function<AppDetails(const QString &snapName)>;
    void setDetailsSource(DetailsSource s) { m_details = std::move(s); }
    void setSnapSource(SnapSource s) { m_snap = std::move(s); }
    void setPermissionsSource(PermissionsSource s) { m_permissions = std::move(s); }

    bool screenshotsAllowed() const;

    // Asks for one app's page. `key` is the caller's own name for it (an inventory key, a Browse app key), returned
    // with the answer. `flatpakItemId` ("app/org.kde.krita/x86_64/stable@system") also asks for its permissions.
    // `snapName` is a snap the app comes as: when the catalogue knows nothing about the app, the Snap store's page
    // for it is used instead. The answer: AppDetails::toVariant() plus {permissions: [...], permissionsKnown: bool}.
    Q_INVOKABLE void request(const QString &key, const QString &appstreamId, bool preferFlatpak = false,
                             const QString &flatpakItemId = {}, const QString &snapName = {});

  Q_SIGNALS:
    void detailsReady(const QString &key, const QVariantMap &details);
    void screenshotsAllowedChanged();

  private:
    CatalogService *m_catalog;
    Preferences *m_prefs;
    DetailsSource m_details;
    PermissionsSource m_permissions;
    SnapSource m_snap;
    QHash<QString, QVariantMap> m_cache; // by appstream id + flavour + flatpak item
    bool m_screenshotsWereAllowed = true;

    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

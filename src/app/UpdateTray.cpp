// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UpdateTray.h"

#include "model/Preferences.h"
#include "model/UpdateController.h"

#include <KLocalizedString>
#include <KNotification>
#include <KStatusNotifierItem>

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QTimer>

UpdateTray::UpdateTray(Wrangler::UpdateController *updates, Wrangler::Preferences *prefs, QObject *parent)
    : QObject(parent), m_updates(updates), m_prefs(prefs)
{
}

void UpdateTray::start()
{
    m_item = new KStatusNotifierItem(QStringLiteral("wrangler-updates"), this);
    m_item->setCategory(KStatusNotifierItem::ApplicationStatus);
    m_item->setTitle(i18n("Wrangler"));
    m_item->setIconByName(QStringLiteral("system-software-update"));
    m_item->setStatus(KStatusNotifierItem::Passive); // hidden until there is something to say
    m_item->setToolTip(QStringLiteral("system-software-update"), i18n("Wrangler"), i18n("No updates waiting"));
    m_item->setStandardActionsEnabled(false);

    auto *menu = new QMenu;
    menu->addAction(QIcon::fromTheme(QStringLiteral("system-software-update")), i18n("Open Wrangler"), this, [this] {
        if (m_open) {
            m_open();
        }
    });
    menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Check for updates now"), m_updates,
                    &Wrangler::UpdateController::check);
    menu->addSeparator();
    menu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), i18n("Quit"), qApp, &QCoreApplication::quit);
    m_item->setContextMenu(menu);
    connect(m_item, &KStatusNotifierItem::activateRequested, this, [this] {
        if (m_open) {
            m_open();
        }
    });

    connect(m_updates, &Wrangler::UpdateController::checked, this, &UpdateTray::onChecked);
    m_timer = new QTimer(this);
    m_timer->setInterval(m_prefs->updateCheckHours() * 3600 * 1000);
    connect(m_timer, &QTimer::timeout, m_updates, &Wrangler::UpdateController::check);
    connect(m_prefs, &Wrangler::Preferences::changed, this,
            [this] { m_timer->setInterval(m_prefs->updateCheckHours() * 3600 * 1000); });
    m_timer->start();
    QTimer::singleShot(20 * 1000, m_updates,
                       &Wrangler::UpdateController::check); // the first look, once the desktop has settled
}

void UpdateTray::onChecked(int count)
{
    m_item->setStatus(count > 0 ? KStatusNotifierItem::Active : KStatusNotifierItem::Passive);
    m_item->setToolTip(QStringLiteral("system-software-update"), i18n("Wrangler"),
                       count > 0 ? i18np("%1 update waiting", "%1 updates waiting", count)
                                 : i18n("No updates waiting"));
    if (count > m_lastNotified && count > 0) {
        auto *n = new KNotification(QStringLiteral("updatesAvailable"));
        n->setComponentName(QStringLiteral("wrangler"));
        n->setTitle(i18n("Updates available"));
        n->setText(i18np("%1 update is waiting.", "%1 updates are waiting.", count));
        n->setIconName(QStringLiteral("system-software-update"));
        n->sendEvent();
    }
    m_lastNotified = count;
}

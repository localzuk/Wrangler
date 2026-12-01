// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "RestartNotifier.h"

#include "updates/RestartMonitor.h"

#include <KLocalizedString>
#include <KNotification>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QTimer>

#include <chrono>
#include <utility>

RestartNotifier::RestartNotifier(Wrangler::RestartMonitor *monitor, QObject *parent)
    : QObject(parent), m_monitor(monitor)
{
    connect(m_monitor, &Wrangler::RestartMonitor::changed, this, &RestartNotifier::update);
    update();
}

void RestartNotifier::update()
{
    if (m_notification) { // replace it, so a new reason pops up again rather than updating out of sight
        m_closingOurselves = true;
        m_notification->close();
        m_closingOurselves = false;
    }
    if (m_monitor->needed()) {
        show();
    }
}

void RestartNotifier::show()
{
    auto *n = new KNotification(QStringLiteral("restartNeeded"), KNotification::Persistent);
    n->setComponentName(QStringLiteral("wrangler"));
    n->setTitle(i18n("Restart needed"));
    n->setText(m_monitor->reason());
    n->setIconName(QStringLiteral("system-reboot"));
    KNotificationAction *restart = n->addAction(i18n("Restart now"));
    connect(restart, &KNotificationAction::activated, this, [this] {
        m_restartChosen = true;
        requestRestart();
        // If the restart was cancelled, remind again a little later.
        QTimer::singleShot(std::chrono::minutes(2), this, [this] {
            if (!m_notification && m_monitor->needed()) {
                show();
            }
        });
    });
    connect(n, &KNotification::closed, this, [this, n] {
        // Closed by the user (the ✕, or cleared from the history), not replaced by us: leave it for this boot.
        if (!m_closingOurselves && !std::exchange(m_restartChosen, false) && m_notification == n) {
            m_monitor->dismiss();
        }
    });
    m_notification = n;
    n->sendEvent();
}

void RestartNotifier::requestRestart()
{
    // Plasma's own restart prompt, with its countdown and "Cancel". Elsewhere, logind with interactive=true asks
    // polkit, which shows its own confirmation if one is needed.
    auto bus = QDBusConnection::sessionBus();
    const QDBusMessage prompt =
        QDBusMessage::createMethodCall(QStringLiteral("org.kde.LogoutPrompt"), QStringLiteral("/LogoutPrompt"),
                                       QStringLiteral("org.kde.LogoutPrompt"), QStringLiteral("promptReboot"));
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(prompt));
    QObject::connect(w, &QDBusPendingCallWatcher::finished, w, [](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (!w->isError()) {
            return;
        }
        QDBusMessage reboot = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
            QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("Reboot"));
        reboot << true;
        QDBusConnection::systemBus().asyncCall(reboot);
    });
}

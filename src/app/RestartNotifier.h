// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>

class KNotification;

namespace Wrangler
{
class RestartMonitor;
}

// Shows "Restart needed" as a notification that stays on screen, the way Discover does: it has no timeout, so it
// stays above the notification area until the computer restarts or the user closes it. Closing it sets the reminder
// aside for this boot; "Restart now" asks the desktop to restart (with its usual confirmation).
class RestartNotifier : public QObject
{
    Q_OBJECT
  public:
    explicit RestartNotifier(Wrangler::RestartMonitor *monitor, QObject *parent = nullptr);

  private:
    void update();
    void show();
    static void requestRestart();

    Wrangler::RestartMonitor *m_monitor;
    QPointer<KNotification> m_notification;
    bool m_closingOurselves = false;
    bool m_restartChosen = false;
};

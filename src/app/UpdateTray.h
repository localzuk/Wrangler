// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

#include <functional>

class KStatusNotifierItem;
class QTimer;

namespace Wrangler
{
class UpdateController;
class Preferences;
} // namespace Wrangler

// An optional system tray icon that shows how many updates are waiting. It checks on a timer the user sets and says
// so once when the number goes up; it never installs anything by itself.
class UpdateTray : public QObject
{
    Q_OBJECT
  public:
    UpdateTray(Wrangler::UpdateController *updates, Wrangler::Preferences *prefs, QObject *parent = nullptr);
    // Called when the user clicks the icon or "Open Wrangler".
    void setOpenHandler(std::function<void()> open) { m_open = std::move(open); }
    void start();

  private:
    void onChecked(int count);

    Wrangler::UpdateController *m_updates;
    Wrangler::Preferences *m_prefs;
    KStatusNotifierItem *m_item = nullptr;
    QTimer *m_timer = nullptr;
    std::function<void()> m_open;
    int m_lastNotified = 0;
};

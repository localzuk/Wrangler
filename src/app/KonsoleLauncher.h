// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "aur/AurInstall.h"

#include <QPointer>

#include <QWidget>
#include <functional>

// Runs a command in a Konsole part inside its own window, so the user can watch and type into the AUR helper (sudo
// password prompts, its own review questions). If the Konsole part is not installed it falls back to the user's
// terminal emulator.
class KonsoleLauncher : public Wrangler::TerminalLauncher
{
    Q_OBJECT
  public:
    explicit KonsoleLauncher(QObject *parent = nullptr);
    void launch(const QString &title, const QStringList &command) override;
    bool isRunning() const override { return m_running; }
    void closeWindow() override;
    static bool partAvailable();

  private Q_SLOTS:
    void onProgramExited();

  private:
    void launchExternal(const QStringList &command);
    bool m_running = false;
    QPointer<QWidget> m_window;
    std::function<void()> m_finish;
};

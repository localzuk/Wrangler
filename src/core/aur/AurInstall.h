// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jobs/Job.h"
#include "jobs/PendingWork.h"

#include <QObject>
#include <QStringList>

#include <functional>

namespace Wrangler
{
// AUR packages are built from a recipe anyone can submit. Wrangler shows the recipe, then hands the build to the user's
// own AUR helper in a terminal they can see and type into: the build runs as the user, and any password is typed
// into the helper's own prompt, never into Wrangler.
QString detectAurHelper(const QStringList &candidates = {QStringLiteral("paru"), QStringLiteral("yay")});
// The command to run. It deliberately has no --noconfirm and no option that skips the helper's own review step.
QStringList aurHelperCommand(const QString &helper, const QString &package);
bool validAurName(const QString &name);

// Something that can run a command in a terminal and say when it is closed. The app provides one backed by the Konsole
// part; tests provide a recorder. The exit code is not always known, so success is checked afterwards.
class TerminalLauncher : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;
    // Emits finished() exactly once per launch, when the program has ended or could not be started.
    virtual void launch(const QString &title, const QStringList &command) = 0;
    // A terminal from an earlier launch is still open.
    virtual bool isRunning() const { return false; }
    // Closes the window of the last launch, if it is still open. Called once the build is known to have worked; after
    // a failure the window is left open so the output can be read.
    virtual void closeWindow() {}
  Q_SIGNALS:
    void finished();
};

// Opens the terminal and finishes when it is closed, with success decided by `verify` (is the package there now?).
class AurTerminalJob : public Job
{
    Q_OBJECT
  public:
    AurTerminalJob(TerminalLauncher *launcher, const QString &title, const QStringList &command,
                   std::function<bool()> verify, bool runningAsRoot, QObject *parent = nullptr);
    // Runs on a worker thread just before the terminal opens; a non-empty answer is the reason not to open it
    // (for example: the recipe on the AUR is no longer the one the user reviewed).
    void setPrecheck(std::function<QString()> precheck) { m_precheck = std::move(precheck); }
    void start() override;
    void cancel() override;

  private:
    void launchTerminal();
    TerminalLauncher *m_launcher;
    std::function<QString()> m_precheck;
    bool m_launched = false;
    QString m_title;
    QStringList m_command;
    std::function<bool()> m_verify;
    bool m_root;
    PendingWork m_work; // last: the precheck must not outlive the job
};
} // namespace Wrangler

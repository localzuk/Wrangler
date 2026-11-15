// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "aur/AurInstall.h"

#include <QRegularExpression>
#include <QStandardPaths>

namespace Wrangler
{
QString detectAurHelper(const QStringList &candidates)
{
    for (const QString &c : candidates) {
        if (!QStandardPaths::findExecutable(c).isEmpty()) {
            return c;
        }
    }
    return {};
}

bool validAurName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$"));
    return !name.isEmpty() && name.size() <= 255 && re.match(name).hasMatch();
}

QStringList aurHelperCommand(const QString &helper, const QString &package)
{
    if (!validAurName(package) || (helper != QLatin1String("paru") && helper != QLatin1String("yay"))) {
        return {};
    }
    // --needed: no reinstall of what is current. Everything else is left to the helper, including its review prompt.
    return {helper, QStringLiteral("-S"), QStringLiteral("--needed"), QStringLiteral("--"), package};
}

AurTerminalJob::AurTerminalJob(TerminalLauncher *launcher, const QString &title, const QStringList &command,
                               std::function<bool()> verify, bool runningAsRoot, QObject *parent)
    : Job(parent), m_launcher(launcher), m_title(title), m_command(command), m_verify(std::move(verify)),
      m_root(runningAsRoot)
{
}

void AurTerminalJob::start()
{
    if (m_root) {
        log(tr("Wrangler is running as root. AUR packages must never be built as root, so nothing was started."));
        finish({false, tr("AUR builds must not run as root")});
        return;
    }
    if (m_command.isEmpty() || !m_launcher) {
        finish({false, tr("No AUR helper (paru or yay) is installed")});
        return;
    }
    log(tr("Opening a terminal for: %1").arg(m_command.join(QLatin1Char(' '))));
    log(tr("The build and any password prompt happen in that terminal, not in Wrangler."));
    connect(
        m_launcher, &TerminalLauncher::finished, this,
        [this] {
            const bool ok = m_verify && m_verify();
            log(ok ? tr("The package is installed.")
                   : tr("The package is not installed (the build was cancelled or failed)."));
            finish({ok, ok ? tr("Installed from the AUR")
                           : tr("Not installed: the terminal was closed before the build finished")});
        },
        Qt::SingleShotConnection);
    m_launcher->launch(m_title, m_command);
}
} // namespace Wrangler

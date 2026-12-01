// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

namespace Wrangler
{
// Knows whether the computer needs a restart for an update to take effect, and keeps knowing it when Wrangler is
// closed and opened again before then.
//
// Two things say so. An update Wrangler ran that changed the kernel, systemd, glibc, a driver and the like
// (markNeeded) is written to a small state file together with this boot's id; the file counts only while the boot id
// still matches, so a restart clears it. And whatever installed it, a new kernel whose modules have replaced the
// running kernel's (no /usr/lib/modules/<running release> any more) means a restart is needed too.
class RestartMonitor : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool needed READ needed NOTIFY changed)
  public:
    struct Paths {
        QString stateFile;  // where markNeeded/dismiss remember things
        QString bootIdFile = QStringLiteral("/proc/sys/kernel/random/boot_id");
        QString modulesDir = QStringLiteral("/usr/lib/modules");
        QString kernelRelease; // empty: the running kernel's (uname -r)
    };
    explicit RestartMonitor(Paths paths, QObject *parent = nullptr);

    // A restart is needed and the user has not set the reminder aside for this boot.
    bool needed() const { return m_needed && !m_dismissed; }
    // A restart is needed, whether or not the reminder was set aside.
    bool pending() const { return m_needed; }
    QString reason() const { return m_reason; }

    // Looks again (after a task finished, or on the update timer). Emits changed() when the answer moves.
    void recheck();
    // An update just changed something that only takes effect after a restart.
    void markNeeded();
    // The user closed the reminder: do not bring it back until the next boot, unless something new needs a restart.
    void dismiss();

  Q_SIGNALS:
    void changed();

  private:
    QString bootId() const;
    bool kernelReplaced() const;
    void save() const;

    Paths m_paths;
    bool m_needed = false;
    bool m_dismissed = false;
    bool m_marked = false; // markNeeded in this boot (persisted)
    QString m_reason;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "RestartMonitor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSysInfo>

namespace Wrangler
{
RestartMonitor::RestartMonitor(Paths paths, QObject *parent) : QObject(parent), m_paths(std::move(paths))
{
    if (m_paths.kernelRelease.isEmpty()) {
        m_paths.kernelRelease = QSysInfo::kernelVersion();
    }
    // What an earlier run remembered counts only for the boot it was written in.
    QFile f(m_paths.stateFile);
    if (!m_paths.stateFile.isEmpty() && f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        const QString boot = bootId();
        if (!boot.isEmpty() && o.value(QStringLiteral("bootId")).toString() == boot) {
            m_marked = o.value(QStringLiteral("marked")).toBool();
            m_dismissed = o.value(QStringLiteral("dismissed")).toBool();
        } else {
            f.close();
            QFile::remove(m_paths.stateFile); // restarted since: nothing left to remind about
        }
    }
    recheck();
}

QString RestartMonitor::bootId() const
{
    QFile f(m_paths.bootIdFile);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromLatin1(f.readAll()).trimmed();
}

bool RestartMonitor::kernelReplaced() const
{
    // Arch removes the old kernel's modules when the new one is installed. Without a modules folder at all (a
    // container, another layout) there is nothing to go by, so say nothing.
    if (m_paths.kernelRelease.isEmpty() || !QFileInfo(m_paths.modulesDir).isDir()) {
        return false;
    }
    return !QFileInfo(m_paths.modulesDir + QLatin1Char('/') + m_paths.kernelRelease).isDir();
}

void RestartMonitor::recheck()
{
    const bool kernel = kernelReplaced();
    const bool wasNeeded = needed();
    m_needed = m_marked || kernel;
    m_reason = kernel ? tr("A new kernel was installed. Restart the computer to start using it.")
                      : tr("The update included the kernel or core system libraries. Restart the computer so they "
                           "take effect.");
    if (needed() != wasNeeded) {
        Q_EMIT changed();
    }
}

void RestartMonitor::markNeeded()
{
    const bool wasNeeded = needed();
    m_marked = true;
    m_dismissed = false; // something new: remind again even if the last reminder was closed
    save();
    recheck();
    if (wasNeeded) {
        Q_EMIT changed(); // already showing: still worth saying again
    }
}

void RestartMonitor::dismiss()
{
    if (m_dismissed) {
        return;
    }
    const bool wasNeeded = needed();
    m_dismissed = true;
    save();
    if (wasNeeded) {
        Q_EMIT changed();
    }
}

void RestartMonitor::save() const
{
    const QString boot = bootId();
    if (m_paths.stateFile.isEmpty() || boot.isEmpty()) {
        return;
    }
    QDir().mkpath(QFileInfo(m_paths.stateFile).absolutePath());
    QSaveFile f(m_paths.stateFile);
    if (!f.open(QIODevice::WriteOnly)) {
        return;
    }
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("bootId"), boot},
                                      {QStringLiteral("marked"), m_marked},
                                      {QStringLiteral("dismissed"), m_dismissed}})
                .toJson(QJsonDocument::Compact));
    f.commit();
}
} // namespace Wrangler

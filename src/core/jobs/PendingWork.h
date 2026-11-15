// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QFuture>
#include <QList>

namespace Wrangler
{
// Background work that captures its owner (`[this]`) must not outlive it. Keep one of these as the LAST member of
// the owning class: members are destroyed in reverse order, so it waits for every unfinished task while the
// members those tasks use still exist.
class PendingWork
{
  public:
    PendingWork() = default;
    PendingWork(const PendingWork &) = delete;
    PendingWork &operator=(const PendingWork &) = delete;
    ~PendingWork() { waitForAll(); }

    template <typename T> QFuture<T> track(QFuture<T> future)
    {
        m_futures.removeIf([](const QFuture<void> &f) { return f.isFinished(); });
        m_futures.append(QFuture<void>(future));
        return future;
    }

    void waitForAll()
    {
        for (QFuture<void> &f : m_futures) {
            f.waitForFinished();
        }
        m_futures.clear();
    }

  private:
    QList<QFuture<void>> m_futures;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Types.h"

#include <QDateTime>
#include <QList>
#include <QString>

namespace Wrangler
{
struct HistoryEntry {
    QDateTime time;
    Source source = Source::Native;
    QString action; // install, upgrade, downgrade, reinstall, remove, other
    QString name;   // package name, Flatpak application id, snap name
    QString from;   // version before (upgrade/downgrade/remove)
    QString to;     // version after (install/upgrade/downgrade)
    QString detail; // where it came from, or a failure note
};

// pacman.log: "[2026-11-14T21:30:05+0100] [ALPM] upgraded foo (1.0-1 -> 1.1-1)".
QList<HistoryEntry> parsePacmanLog(const QByteArray &log);
// `flatpak history --columns=time,change,ref,remote,installation` as tab-separated lines.
QList<HistoryEntry> parseFlatpakHistory(const QString &text);
// snapd's /v2/changes?select=all answer.
QList<HistoryEntry> parseSnapChanges(const QByteArray &json);

// Readers for the real sources; each returns nothing, quietly, if its source is not there.
QList<HistoryEntry> readPacmanLog(const QString &path = QStringLiteral("/var/log/pacman.log"), int maxEntries = 20000);
QList<HistoryEntry> readFlatpakHistory();
QList<HistoryEntry> readSnapChanges(const QString &socketPath = QStringLiteral("/run/snapd.socket"));
// Newest first.
QList<HistoryEntry> mergeHistory(const QList<QList<HistoryEntry>> &sources);
} // namespace Wrangler

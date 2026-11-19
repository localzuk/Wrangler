// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "helper/AlpmOps.h"

#include <QString>
#include <QStringList>

#include <functional>

namespace Wrangler::Alpm
{
// Updates system-wide Flatpak items as root, so one authorisation covers them and the pacman update. This runs inside
// the KAuth helper, so it is small and strict: only refs that are installed system-wide right now, updated with the
// real `flatpak` command, never anything new and never a user's own installation.

// "app/org.kde.krita/x86_64/stable" or "runtime/..." with nothing else in it: no option can hide in a ref.
bool validFlatpakRef(const QString &ref);

// Runs `<program> update --system ...` for `refs`. `program` is /usr/bin/flatpak outside tests. Each output line goes
// to ctx.log.
Result updateSystemFlatpaks(const Context &ctx, const QStringList &refs,
                            const QString &program = QStringLiteral("/usr/bin/flatpak"));
} // namespace Wrangler::Alpm

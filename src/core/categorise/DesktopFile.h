// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace Wrangler
{
struct DesktopInfo {
    bool valid = false;
    QString name;
    QStringList categories;
    bool terminal = false;
    bool noDisplay = false;
    QString icon;
    QString comment;
    QString appImageVersion;
};

// Minimal [Desktop Entry] parser; ignores localised keys.
DesktopInfo parseDesktopFile(const QString &path);
DesktopInfo parseDesktopData(const QByteArray &data);
} // namespace Wrangler

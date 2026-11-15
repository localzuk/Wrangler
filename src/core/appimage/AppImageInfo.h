// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "categorise/DesktopFile.h"

#include <QByteArray>
#include <QString>

namespace Wrangler
{
// Everything here reads an AppImage without ever executing it.
struct AppImageInfo {
    bool valid = false; // a readable type-2 image with a desktop entry
    int type = 0;       // 1, 2 or 0 when not an AppImage
    qint64 offset = -1; // squashfs offset (type 2)
    DesktopInfo desktop;
    QString iconName;   // Icon= from the desktop entry
    QString iconSuffix; // "png" / "svg" when iconData is set
    QByteArray iconData;
};

// 2 for a type-2 AppImage, 1 for type 1, 0 otherwise.
int appImageType(const QString &path);
// Offset of the squashfs image inside a type-2 AppImage (end of the ELF section header table), or -1.
qint64 squashfsOffset(const QString &path);
// The raw `.upd_info` ELF section (update information string), or empty.
QString readUpdateInformation(const QString &path);
// Desktop entry (and optionally icon) via unsquashfs at the computed offset.
AppImageInfo readAppImageInfo(const QString &path, bool withIcon);
} // namespace Wrangler

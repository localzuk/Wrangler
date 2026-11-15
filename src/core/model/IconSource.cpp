// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/IconSource.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

namespace Wrangler::IconSource
{
QString fileUrl(const QString &path)
{
    return (!path.isEmpty() && QFileInfo(path).isFile()) ? QUrl::fromLocalFile(path).toString() : QString();
}

QString fromDesktopValue(const QString &valueIn, const QString &snapRoot)
{
    QString value = valueIn.trimmed();
    if (value.isEmpty()) {
        return {};
    }
    if (!snapRoot.isEmpty()) {
        value.replace(QStringLiteral("${SNAP}"), snapRoot);
        value.replace(QStringLiteral("$SNAP"), snapRoot);
    }
    if (QDir::isAbsolutePath(value)) {
        return fileUrl(value); // an absolute path that is not there is no icon, not a theme name
    }
    return value;
}

QString findInThemeRoots(const QStringList &roots, const QString &name)
{
    if (name.isEmpty() || name.contains(QLatin1Char('/'))) {
        return {};
    }
    QString best;
    int bestSize = -1;
    for (const QString &root : roots) {
        const QDir hicolor(root + QStringLiteral("/icons/hicolor"));
        for (const QString &sizeDir : hicolor.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString svg = hicolor.filePath(sizeDir + QStringLiteral("/apps/") + name + QStringLiteral(".svg"));
            if (QFileInfo(svg).isFile()) {
                return fileUrl(svg); // scalable is always the best choice
            }
            const QString png = hicolor.filePath(sizeDir + QStringLiteral("/apps/") + name + QStringLiteral(".png"));
            // "128x128" and "128x128@2" both start with the size.
            const int size = sizeDir.section(QLatin1Char('x'), 0, 0).toInt();
            if (size > 0 && size <= 512 && size > bestSize && QFileInfo(png).isFile()) {
                best = png;
                bestSize = size;
            }
        }
    }
    return fileUrl(best);
}

QString forFlatpak(const QString &deployDir, const QString &appId)
{
    if (deployDir.isEmpty() || appId.isEmpty()) {
        return {};
    }
    const QString found = findInThemeRoots({deployDir + QStringLiteral("/files/share")}, appId);
    if (!found.isEmpty()) {
        return found;
    }
    // Some apps ship the icon under another name: the desktop entry says which.
    return {};
}

QString forSnap(const QString &snapName, const QString &snapdIcon, const QString &desktopIconValue)
{
    if (QDir::isAbsolutePath(snapdIcon)) {
        const QString u = fileUrl(snapdIcon);
        if (!u.isEmpty()) {
            return u;
        }
    }
    for (const QString &base : {QStringLiteral("/snap/"), QStringLiteral("/var/lib/snapd/snap/")}) {
        for (const QString &suffix : {QStringLiteral("png"), QStringLiteral("svg")}) {
            const QString u = fileUrl(base + snapName + QStringLiteral("/current/meta/gui/icon.") + suffix);
            if (!u.isEmpty()) {
                return u;
            }
        }
    }
    return fromDesktopValue(desktopIconValue, QStringLiteral("/snap/") + snapName + QStringLiteral("/current"));
}
} // namespace Wrangler::IconSource

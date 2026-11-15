// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "categorise/DesktopFile.h"

#include <QFile>

namespace Wrangler
{
DesktopInfo parseDesktopData(const QByteArray &data)
{
    DesktopInfo info;
    bool inEntry = false;
    const QList<QByteArray> lines = data.split('\n');
    for (const QByteArray &raw : lines) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        if (line.startsWith('[')) {
            inEntry = line == "[Desktop Entry]";
            continue;
        }
        if (!inEntry) {
            continue;
        }
        const qsizetype eq = line.indexOf('=');
        if (eq < 0) {
            continue;
        }
        const QByteArray key = line.left(eq).trimmed();
        const QString value = QString::fromUtf8(line.mid(eq + 1).trimmed());
        if (key == "Name") {
            info.name = value;
        } else if (key == "Categories") {
            info.categories = value.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        } else if (key == "Terminal") {
            info.terminal = value == QLatin1String("true");
        } else if (key == "NoDisplay") {
            info.noDisplay = value == QLatin1String("true");
        } else if (key == "Comment") {
            info.comment = value;
        } else if (key == "X-AppImage-Version") {
            info.appImageVersion = value;
        } else if (key == "Icon") {
            info.icon = value;
        }
        info.valid = true;
    }
    return info;
}

DesktopInfo parseDesktopFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return parseDesktopData(f.read(64 * 1024));
}
} // namespace Wrangler

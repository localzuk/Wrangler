// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImageInfo.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>

namespace Wrangler
{
namespace
{
quint64 le(const QByteArray &b, int off, int n)
{
    quint64 v = 0;
    for (int i = n - 1; i >= 0; --i) {
        v = (v << 8) | quint8(b.at(off + i));
    }
    return v;
}

// Real application icons are a few hundred kilobytes at most.
constexpr qint64 MaxIconBytes = 4 * 1024 * 1024;

bool isElf64(const QByteArray &h)
{
    return h.size() >= 64 &&
           h.startsWith("\x7f"
                        "ELF") &&
           h[4] == 2 && h[5] == 1;
}

bool runUnsquashfs(const QString &image, qint64 offset, const QString &dest, const QStringList &patterns)
{
    QProcess p;
    p.start(QStringLiteral("unsquashfs"),
            QStringList{QStringLiteral("-o"), QString::number(offset), QStringLiteral("-f"), QStringLiteral("-n"),
                        QStringLiteral("-d"), dest, image} +
                patterns);
    if (!p.waitForFinished(30000)) {
        p.kill();
        return false;
    }
    return true;
}
} // namespace

int appImageType(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    const QByteArray h = f.read(16);
    if (h.size() < 11 ||
        !h.startsWith("\x7f"
                      "ELF") ||
        h.mid(8, 2) != "AI") {
        return 0;
    }
    return h[10] == 2 ? 2 : (h[10] == 1 ? 1 : 0);
}

qint64 squashfsOffset(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QByteArray h = f.read(64);
    if (!isElf64(h) || h.mid(8, 3) != QByteArray("AI\x02", 3)) {
        return -1;
    }
    const qint64 offset = qint64(le(h, 0x28, 8) + le(h, 0x3A, 2) * le(h, 0x3C, 2));
    f.seek(offset);
    return f.read(4) == "hsqs" ? offset : -1;
}

QString readUpdateInformation(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray h = f.read(64);
    if (!isElf64(h)) {
        return {};
    }
    const quint64 shoff = le(h, 0x28, 8), shentsize = le(h, 0x3A, 2), shnum = le(h, 0x3C, 2), shstrndx = le(h, 0x3E, 2);
    if (shentsize < 64 || shnum == 0 || shnum > 4096 || shstrndx >= shnum) {
        return {};
    }
    auto section = [&](quint64 idx, quint64 &offset, quint64 &size, quint64 &nameOff) {
        f.seek(qint64(shoff + idx * shentsize));
        const QByteArray s = f.read(64);
        if (s.size() < 64) {
            return false;
        }
        nameOff = le(s, 0, 4);
        offset = le(s, 0x18, 8);
        size = le(s, 0x20, 8);
        return true;
    };
    quint64 strOff = 0, strSize = 0, dummy = 0;
    if (!section(shstrndx, strOff, strSize, dummy) || strSize > (1 << 20)) {
        return {};
    }
    f.seek(qint64(strOff));
    const QByteArray names = f.read(qint64(strSize));
    for (quint64 i = 0; i < shnum; ++i) {
        quint64 off = 0, size = 0, nameOff = 0;
        if (!section(i, off, size, nameOff) || nameOff >= quint64(names.size())) {
            continue;
        }
        if (QByteArray(names.constData() + nameOff) == ".upd_info" && size > 0 && size <= 4096) {
            f.seek(qint64(off));
            const QByteArray data = f.read(qint64(size));
            return QString::fromUtf8(data.left(data.indexOf('\0') < 0 ? data.size() : data.indexOf('\0'))).trimmed();
        }
    }
    return {};
}

AppImageInfo readAppImageInfo(const QString &path, bool withIcon)
{
    AppImageInfo info;
    info.type = appImageType(path);
    info.offset = squashfsOffset(path);
    if (info.offset < 0) {
        return info;
    }
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        return info;
    }
    const QString dest = tmp.filePath(QStringLiteral("x"));
    if (!runUnsquashfs(path, info.offset, dest,
                       {QStringLiteral("usr/share/applications/*.desktop"), QStringLiteral("*.desktop")})) {
        return info;
    }
    QDirIterator it(dest, {QStringLiteral("*.desktop")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const DesktopInfo d = parseDesktopFile(it.next());
        if (d.valid) {
            info.desktop = d;
            info.valid = true;
            break;
        }
    }
    info.iconName = info.desktop.icon;
    if (!withIcon || !info.valid || info.iconName.isEmpty()) {
        return info;
    }

    // Second pass: only the icon this entry names (plus .DirIcon as a last resort).
    const QString iconDest = tmp.filePath(QStringLiteral("icons"));
    const QString n = info.iconName;
    if (!runUnsquashfs(path, info.offset, iconDest,
                       {n + QStringLiteral(".png"), n + QStringLiteral(".svg"),
                        QStringLiteral("usr/share/icons/hicolor/*/apps/") + n + QStringLiteral(".png"),
                        QStringLiteral("usr/share/icons/hicolor/*/apps/") + n + QStringLiteral(".svg"),
                        QStringLiteral(".DirIcon")})) {
        return info;
    }
    QString best;
    qint64 bestSize = -1;
    QDirIterator ic(iconDest, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (ic.hasNext()) {
        const QString p = ic.next();
        const QString suffix = QFileInfo(p).suffix().toLower();
        const qint64 sz = QFileInfo(p).size();
        if (sz > MaxIconBytes) {
            continue; // an "icon" this big is not one; it would only be copied into the icon theme folder
        }
        const bool isSvg = suffix == QLatin1String("svg");
        // Prefer scalable icons, otherwise the biggest raster image.
        if (isSvg || (best.isEmpty() || (!best.endsWith(QLatin1String(".svg")) && sz > bestSize))) {
            best = p;
            bestSize = sz;
            if (isSvg) {
                break;
            }
        }
    }
    if (!best.isEmpty()) {
        QFile f(best);
        if (f.open(QIODevice::ReadOnly)) {
            info.iconData = f.readAll();
            const QString s = QFileInfo(best).suffix().toLower();
            info.iconSuffix = s.isEmpty() ? QStringLiteral("png") : s; // .DirIcon carries no suffix; it is a PNG
        }
    }
    return info;
}
} // namespace Wrangler

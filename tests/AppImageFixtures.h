// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QString>

// Builds tiny but real type-2 AppImages (ELF stub + squashfs) for tests. Nothing here is executed.
namespace fixtures
{
inline void put(QByteArray &b, int off, quint64 v, int n)
{
    for (int i = 0; i < n; ++i) {
        b[off + i] = char((v >> (8 * i)) & 0xff);
    }
}

// ELF64 stub with three sections (null, .upd_info, .shstrtab); squashfs starts right after the header table.
inline QByteArray elfStub(const QByteArray &updInfo)
{
    const QByteArray strtab = QByteArray("\0.upd_info\0.shstrtab\0", 21);
    QByteArray upd = updInfo;
    upd.resize(qMax<qsizetype>(upd.size(), 1024));
    QByteArray h(64, '\0');
    h.replace(0, 4,
              "\x7f"
              "ELF");
    h[4] = 2;
    h[5] = 1;
    h.replace(8, 3, QByteArray("AI\x02", 3));
    const quint64 updOff = 64 + strtab.size(), shoff = updOff + upd.size();
    put(h, 0x28, shoff, 8);
    put(h, 0x3A, 64, 2);
    put(h, 0x3C, 3, 2);
    put(h, 0x3E, 2, 2);
    QByteArray sh(3 * 64, '\0');
    put(sh, 64, 1, 4);
    put(sh, 64 + 0x18, updOff, 8);
    put(sh, 64 + 0x20, upd.size(), 8);
    put(sh, 128, 11, 4);
    put(sh, 128 + 0x18, 64, 8);
    put(sh, 128 + 0x20, strtab.size(), 8);
    return h + strtab + upd + sh;
}

// Writes an AppImage called `name` into `dir`; `scratch` is any writable folder for the build.
inline QString buildAppImage(const QString &scratch, const QString &dir, const QString &fileName,
                             const QString &appName, const QString &version = QStringLiteral("1.0"),
                             const QByteArray &payload = {}, const QByteArray &updInfo = {}, bool executable = false)
{
    static int counter = 0;
    const QString work = scratch + QStringLiteral("/fx%1").arg(++counter);
    QDir().mkpath(work + QStringLiteral("/usr/share/applications"));
    QFile d(work + QStringLiteral("/usr/share/applications/app.desktop"));
    d.open(QIODevice::WriteOnly);
    d.write(QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nComment=Test "
                           "comment\nExec=AppRun\nIcon=testicon\nCategories=Graphics;\nX-AppImage-Version=%2\n")
                .arg(appName, version)
                .toUtf8());
    d.close();
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(Qt::red);
    img.save(work + QStringLiteral("/testicon.png"));
    QFile pl(work + QStringLiteral("/payload.bin"));
    pl.open(QIODevice::WriteOnly);
    pl.write(payload);
    pl.close();
    QFile::link(QStringLiteral("usr/share/applications/app.desktop"), work + QStringLiteral("/app.desktop"));
    QProcess p;
    p.start(QStringLiteral("mksquashfs"), {work, work + QStringLiteral(".sqfs"), QStringLiteral("-noappend"),
                                           QStringLiteral("-quiet"), QStringLiteral("-no-progress")});
    if (!p.waitForFinished(30000) || p.exitCode() != 0) {
        return {};
    }
    QFile s(work + QStringLiteral(".sqfs"));
    s.open(QIODevice::ReadOnly);
    QDir().mkpath(dir);
    const QString out = dir + QLatin1Char('/') + fileName;
    QFile f(out);
    f.open(QIODevice::WriteOnly);
    f.write(elfStub(updInfo));
    f.write(s.readAll());
    f.close();
    QFile::setPermissions(out, executable ? (QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)
                                          : (QFile::ReadOwner | QFile::WriteOwner));
    return out;
}
} // namespace fixtures

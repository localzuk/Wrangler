// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/appimage/AppImageBackend.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
// Minimal 64-bit LE ELF header with the AppImage type-2 magic and a section header table
// that ends at `shoff + shentsize * shnum`, followed by a squashfs magic.
QByteArray fakeAppImage(const QByteArray &payload = "hsqs-body")
{
    QByteArray h(64, '\0');
    h.replace(0, 4,
              "\x7f"
              "ELF");
    h[4] = 2; // 64-bit
    h[5] = 1; // little endian
    h.replace(8, 3, QByteArray("AI\x02", 3));
    const quint64 shoff = 64;
    const quint16 shentsize = 64, shnum = 2;
    for (int i = 0; i < 8; ++i) {
        h[0x28 + i] = char((shoff >> (8 * i)) & 0xff);
    }
    h[0x3A] = char(shentsize & 0xff);
    h[0x3B] = char(shentsize >> 8);
    h[0x3C] = char(shnum & 0xff);
    h[0x3D] = char(shnum >> 8);
    QByteArray file = h;
    file.append(QByteArray(shentsize * shnum, '\0'));
    file.append("hsqs"); // squashfs starts at 64 + 128 = 192
    file.append(payload);
    return file;
}

void write(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}
} // namespace

class AppImageBackendTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void findsSquashfsOffset()
    {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("a.AppImage")), fakeAppImage());
        QCOMPARE(AppImageBackend::squashfsOffset(dir.filePath(QStringLiteral("a.AppImage"))), qint64(192));

        write(dir.filePath(QStringLiteral("notelf.AppImage")), "just text");
        QCOMPARE(AppImageBackend::squashfsOffset(dir.filePath(QStringLiteral("notelf.AppImage"))), qint64(-1));
    }

    void flagsIdenticalCopiesAgainstTheLibrary()
    {
        QTemporaryDir lib, downloads, cache;
        QVERIFY(lib.isValid() && downloads.isValid() && cache.isValid());
        write(lib.filePath(QStringLiteral("tool-1.AppImage")), fakeAppImage());
        write(downloads.filePath(QStringLiteral("tool-1.AppImage")), fakeAppImage());
        write(downloads.filePath(QStringLiteral("other.AppImage")), fakeAppImage("different"));
        write(downloads.filePath(QStringLiteral("readme.txt")), "ignored");

        AppImageBackend backend({lib.path(), downloads.path()}, cache.filePath(QStringLiteral("c.json")));
        const Inventory inv = backend.readInventory();
        QCOMPARE(inv.items.size(), 3);

        int flagged = 0;
        for (const Item &i : inv.items) {
            QVERIFY(i.explicitlyInstalled);
            QCOMPARE(i.ref.source, Source::AppImage);
            if (i.duplicate) {
                ++flagged;
                QVERIFY(i.origin.startsWith(downloads.path())); // the library copy is the one kept
                QVERIFY(i.duplicateNote.startsWith(QLatin1String("Identical copy")));
            }
        }
        QCOMPARE(flagged, 1);
        QVERIFY(QFile::exists(cache.filePath(QStringLiteral("c.json"))));
    }
};

QTEST_GUILESS_MAIN(AppImageBackendTest)
#include "tst_appimagebackend.moc"

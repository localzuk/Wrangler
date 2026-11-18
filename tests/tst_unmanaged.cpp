// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/unmanaged/UnmanagedBackend.h"
#include "helper/AlpmOps.h"
#include "unmanaged/UnmanagedScanner.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
void write(const QString &path, int bytes = 100, bool exec = false)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(QByteArray(bytes, 'x'));
    if (exec) {
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
    }
}

// A pretend system: /opt, /usr/local and a pacman database that owns a few of the files.
struct Sys {
    QTemporaryDir dir;
    QString root() const { return dir.path(); }
    UnmanagedRoots roots() const
    {
        return {root() + QStringLiteral("/opt"), root() + QStringLiteral("/usr/local"),
                root() + QStringLiteral("/var/lib/pacman")};
    }
    Alpm::Context ctx() const
    {
        Alpm::Context c;
        c.root = root();
        c.dbPath = root() + QStringLiteral("/var/lib/pacman");
        return c;
    }
    void build()
    {
        const QString o = root() + QStringLiteral("/opt/"), l = root() + QStringLiteral("/usr/local/");
        write(o + QStringLiteral("owned/bin/tool"));
        write(o + QStringLiteral("handmade/app.bin"), 300, true);
        write(o + QStringLiteral("handmade/uninstall"), 50, true);
        QDir().mkpath(o + QStringLiteral("empty"));
        write(l + QStringLiteral("spc/run"), 1000, true);
        QDir().mkpath(l + QStringLiteral("bin"));
        QVERIFY(QFile::link(l + QStringLiteral("spc/run"), l + QStringLiteral("bin/spc")));
        write(l + QStringLiteral("bin/script.sh"), 40, true);
        write(l + QStringLiteral("bin/fromapkg"), 10, true);
        QDir().mkpath(l + QStringLiteral("share"));
        QVERIFY(QFile::link(QStringLiteral("../man"), l + QStringLiteral("share/man")));
        QDir().mkpath(l + QStringLiteral("lib/emptyfolder"));
        write(root() + QStringLiteral("/var/lib/pacman/local/pkg-1/files"), 0);
        QFile f(root() + QStringLiteral("/var/lib/pacman/local/pkg-1/files"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(
            "%FILES%\nopt/\nopt/owned/\nopt/owned/bin/\nopt/owned/bin/tool\nusr/local/bin/fromapkg\nusr/bin/other\n");
    }
};
} // namespace

class UnmanagedTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void scanListsOnlyWhatNoPackageOwns()
    {
        Sys s;
        s.build();
        const QList<UnmanagedEntry> found = scanUnmanaged(s.roots());
        QHash<QString, UnmanagedEntry> by;
        for (const UnmanagedEntry &e : found) {
            by.insert(e.name, e);
        }
        QVERIFY(!by.contains(QStringLiteral("owned")));       // a package owns it
        QVERIFY(!by.contains(QStringLiteral("fromapkg")));    // so does this one
        QVERIFY(!by.contains(QStringLiteral("man")));         // manual pages are not software
        QVERIFY(!by.contains(QStringLiteral("emptyfolder"))); // an empty shell folder is not a leftover
        QVERIFY(!by.contains(QStringLiteral("spc")) ||
                by.value(QStringLiteral("spc")).isDir); // its link is not separate
        QCOMPARE(by.size(), 4);

        const UnmanagedEntry hand = by.value(QStringLiteral("handmade"));
        QVERIFY(hand.isDir);
        QCOMPARE(hand.place, QStringLiteral("/opt"));
        QCOMPARE(hand.size, qint64(350));
        QVERIFY(hand.uninstaller.endsWith(QStringLiteral("/handmade/uninstall")));
        QVERIFY(by.value(QStringLiteral("empty")).empty);

        const UnmanagedEntry spc = by.value(QStringLiteral("spc"));
        QCOMPARE(spc.size, qint64(1000));
        QCOMPARE(spc.launchers.size(), 1); // /usr/local/bin/spc starts it
        QVERIFY(by.value(QStringLiteral("script.sh")).kind == UnmanagedEntry::Tool);
        QCOMPARE(by.value(QStringLiteral("script.sh")).place, QStringLiteral("/usr/local/bin"));
    }

    void theBackendLabelsEverythingAsInstalledByHand()
    {
        Sys s;
        s.build();
        UnmanagedBackend b(s.roots());
        const Inventory inv = b.readInventory();
        QCOMPARE(inv.items.size(), 4);
        for (const Item &it : inv.items) {
            QCOMPARE(it.ref.source, Source::Unmanaged);
            QVERIFY(it.summary.contains(QStringLiteral("Installed by hand")));
            QVERIFY(it.summary.contains(QStringLiteral("no package manager tracks it")));
            QCOMPARE(it.category, QStringLiteral("Unmanaged software"));
            QVERIFY(it.explicitlyInstalled);
        }
    }

    void onlyHandInstalledPlacesAreAcceptable()
    {
        Sys s;
        const UnmanagedRoots r = s.roots();
        QVERIFY(isUnmanagedPlace(r, r.opt + QStringLiteral("/thing")));
        QVERIFY(!isUnmanagedPlace(r, r.opt));
        QVERIFY(!isUnmanagedPlace(r, r.opt + QStringLiteral("/thing/inner")));
        QVERIFY(isUnmanagedPlace(r, r.local + QStringLiteral("/spc")));
        QVERIFY(isUnmanagedPlace(r, r.local + QStringLiteral("/bin/script")));
        QVERIFY(!isUnmanagedPlace(r, r.local + QStringLiteral("/bin")));
        QVERIFY(!isUnmanagedPlace(r, r.local + QStringLiteral("/spc/inner")));
        QVERIFY(!isUnmanagedPlace(r, r.local + QStringLiteral("/share/man/man1")));
        QVERIFY(!isUnmanagedPlace(r, s.root() + QStringLiteral("/etc/passwd")));
        QVERIFY(!isUnmanagedPlace(r, r.opt + QStringLiteral("/thing/../../etc")));
    }

    void theHelperDeletesOnlyWhatItShould()
    {
        Sys s;
        s.build();
        const QString o = s.root() + QStringLiteral("/opt/"), l = s.root() + QStringLiteral("/usr/local/");
        const Alpm::Context c = s.ctx();
        QVERIFY(!Alpm::removeUnmanaged(c, {}).ok);
        QVERIFY(!Alpm::removeUnmanaged(c, {o + QStringLiteral("owned")}).ok);        // a package owns it
        QVERIFY(!Alpm::removeUnmanaged(c, {l + QStringLiteral("bin/fromapkg")}).ok); // and this
        QVERIFY(!Alpm::removeUnmanaged(c, {s.root() + QStringLiteral("/opt")}).ok);  // the folder itself
        QVERIFY(!Alpm::removeUnmanaged(c, {l + QStringLiteral("bin")}).ok);
        QVERIFY(!Alpm::removeUnmanaged(c, {o + QStringLiteral("handmade/app.bin")}).ok); // too deep
        QVERIFY(!Alpm::removeUnmanaged(c, {o + QStringLiteral("../etc")}).ok);           // not a plain path
        QVERIFY(!Alpm::removeUnmanaged(c, {QStringLiteral("/etc/passwd")}).ok);          // outside the system
        QVERIFY(QFileInfo::exists(o + QStringLiteral("owned/bin/tool")));
        QVERIFY(QFileInfo::exists(o + QStringLiteral("handmade")));

        // A path reached through a symlinked parent is refused: the link could point anywhere.
        QTemporaryDir elsewhere;
        write(elsewhere.filePath(QStringLiteral("victim")));
        QVERIFY(QFile::link(elsewhere.path(), l + QStringLiteral("share/escape")));
        QVERIFY(!Alpm::removeUnmanaged(c, {l + QStringLiteral("share/escape/victim")}).ok);
        QVERIFY(QFileInfo::exists(elsewhere.filePath(QStringLiteral("victim"))));

        // A launcher link goes without touching what it points at; a folder goes with its contents.
        QVERIFY(QFile::link(elsewhere.path(), o + QStringLiteral("linkout")));
        const Alpm::Result r = Alpm::removeUnmanaged(
            c, {o + QStringLiteral("handmade"), l + QStringLiteral("bin/spc"), o + QStringLiteral("linkout")});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!QFileInfo::exists(o + QStringLiteral("handmade")));
        QVERIFY(!QFileInfo(l + QStringLiteral("bin/spc")).isSymLink());
        QVERIFY(!QFileInfo(o + QStringLiteral("linkout")).isSymLink());
        QVERIFY(QFileInfo::exists(elsewhere.filePath(QStringLiteral("victim")))); // never followed
        QVERIFY(QFileInfo::exists(l + QStringLiteral("spc/run")));                // only what was named
    }
};

QTEST_MAIN(UnmanagedTest)
#include "tst_unmanaged.moc"

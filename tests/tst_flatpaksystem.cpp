// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/FlatpakSystem.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler::Alpm;

namespace
{
// A stand-in for /usr/bin/flatpak: `list` prints what is "installed system-wide", anything else is recorded.
QString fakeFlatpak(const QTemporaryDir &dir, int updateExit = 0)
{
    const QString path = dir.filePath(QStringLiteral("flatpak"));
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(QStringLiteral("#!/bin/sh\n"
                           // Like the real one: runtimes (platforms, language packs) only come with --all.
                           "if [ \"$1\" = list ]; then printf 'org.kde.krita\\tx86_64\\tstable\\n';\n"
                           "case \"$*\" in *--all*) printf 'org.freedesktop.Platform\\tx86_64\\t24.08\\n"
                           "org.kde.krita.Locale\\tx86_64\\tstable\\n';; esac; exit 0; fi\n"
                           "if [ \"$1\" = remote-ls ]; then printf "
                           "'runtime/org.freedesktop.Platform.GL.nvidia-9/x86_64/1.4\\tflathub\\n'; exit 0; fi\n"
                           "if [ \"$1\" = install ]; then echo \"$@\" > '%1/install-args'; exit 0; fi\n"
                           "echo \"$@\" > '%1/args'\n"
                           "echo 'Updating thing'\n"
                           "exit %2\n")
                .arg(dir.path())
                .arg(updateExit)
                .toUtf8());
    f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
    return path;
}
} // namespace

class FlatpakSystemTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void onlyPlainReferencesAreAccepted()
    {
        QVERIFY(validFlatpakRef(QStringLiteral("app/org.kde.krita/x86_64/stable")));
        QVERIFY(validFlatpakRef(QStringLiteral("runtime/org.freedesktop.Platform/x86_64/24.08")));
        QVERIFY(!validFlatpakRef(QStringLiteral("--install")));
        QVERIFY(!validFlatpakRef(QStringLiteral("-y")));
        QVERIFY(!validFlatpakRef(QStringLiteral("app/org.kde.krita/x86_64/stable --install")));
        QVERIFY(!validFlatpakRef(QStringLiteral("app/org.kde.krita/x86_64/stable;rm -rf /")));
        QVERIFY(!validFlatpakRef(QStringLiteral("app/../../etc/x86_64/stable")));
        QVERIFY(!validFlatpakRef(QStringLiteral("other/org.kde.krita/x86_64/stable")));
        QVERIFY(!validFlatpakRef(QStringLiteral("org.kde.krita")));
        QVERIFY(!validFlatpakRef(QString()));
    }

    void runtimesAndLanguagePacksAreUpdatedToo()
    {
        // They are listed only with --all; without it every runtime was refused as "not installed".
        QTemporaryDir dir;
        Context ctx;
        const Result r = updateSystemFlatpaks(ctx,
                                              {QStringLiteral("runtime/org.kde.krita.Locale/x86_64/stable"),
                                               QStringLiteral("runtime/org.freedesktop.Platform/x86_64/24.08")},
                                              fakeFlatpak(dir));
        QVERIFY2(r.ok, qPrintable(r.error));
    }

    void updatesInstalledItemsWithTheSystemFlag()
    {
        QTemporaryDir dir;
        Context ctx;
        QStringList lines;
        ctx.log = [&](const QString &l) { lines << l; };
        const Result r = updateSystemFlatpaks(ctx,
                                              {QStringLiteral("app/org.kde.krita/x86_64/stable"),
                                               QStringLiteral("runtime/org.freedesktop.Platform/x86_64/24.08")},
                                              fakeFlatpak(dir));
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(lines.contains(QStringLiteral("Updating thing"))); // its output reaches the task's log
        QFile args(dir.filePath(QStringLiteral("args")));
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QString a = QString::fromUtf8(args.readAll()).trimmed();
        QCOMPARE(a, QStringLiteral("update --system --noninteractive --assumeyes app/org.kde.krita/x86_64/stable "
                                   "runtime/org.freedesktop.Platform/x86_64/24.08"));
    }

    void itemsNotInstalledYetAreInstalledFromTheirRemote()
    {
        // A new driver extension is offered beside the installed one; flatpak cannot update it by name.
        QTemporaryDir dir;
        Context ctx;
        const Result r =
            updateSystemFlatpaks(ctx,
                                 {QStringLiteral("runtime/org.freedesktop.Platform.GL.nvidia-9/x86_64/1.4"),
                                  QStringLiteral("app/org.kde.krita/x86_64/stable")},
                                 fakeFlatpak(dir));
        QVERIFY2(r.ok, qPrintable(r.error));
        QFile args(dir.filePath(QStringLiteral("args")));
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QString a = QString::fromUtf8(args.readAll());
        QVERIFY(a.contains(QStringLiteral("app/org.kde.krita/x86_64/stable")));
        QVERIFY(!a.contains(QStringLiteral("nvidia"))); // `update` is never asked for it by name
        QFile inst(dir.filePath(QStringLiteral("install-args")));
        QVERIFY(inst.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(inst.readAll()).trimmed(),
                 QStringLiteral("install --system --noninteractive --assumeyes flathub "
                                "runtime/org.freedesktop.Platform.GL.nvidia-9/x86_64/1.4"));
        QVERIFY(r.affected.contains(QStringLiteral("runtime/org.freedesktop.Platform.GL.nvidia-9/x86_64/1.4")));
    }

    void whatNoRemoteOffersIsLeftAlone()
    {
        QTemporaryDir dir;
        Context ctx;
        QStringList lines;
        ctx.log = [&](const QString &l) { lines << l; };
        const Result none =
            updateSystemFlatpaks(ctx, {QStringLiteral("app/org.not.installed/x86_64/stable")}, fakeFlatpak(dir));
        QVERIFY(none.ok);
        QVERIFY(lines.join(QLatin1Char('\n')).contains(QStringLiteral("no remote offers it")));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("args"))));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("install-args"))));
    }

    void refusesWhatIsNotAPlainRef()
    {
        QTemporaryDir dir;
        Context ctx;
        const QString fake = fakeFlatpak(dir);
        QVERIFY(!updateSystemFlatpaks(ctx, {QStringLiteral("--install")}, fake).ok);
        QVERIFY(!updateSystemFlatpaks(ctx, {}, fake).ok);
        // A single bad ref stops all of them, and flatpak is never asked to update anything.
        QVERIFY(
            !updateSystemFlatpaks(ctx, {QStringLiteral("app/org.kde.krita/x86_64/stable"), QStringLiteral("-y")}, fake)
                 .ok);
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("args"))));
        QVERIFY(!updateSystemFlatpaks(ctx, {QStringLiteral("app/org.kde.krita/x86_64/stable")},
                                      dir.filePath(QStringLiteral("missing")))
                     .ok);
    }

    void aFailedUpdateIsReported()
    {
        QTemporaryDir dir;
        Context ctx;
        const Result r =
            updateSystemFlatpaks(ctx, {QStringLiteral("app/org.kde.krita/x86_64/stable")}, fakeFlatpak(dir, 3));
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("3")));
    }
};

QTEST_MAIN(FlatpakSystemTest)
#include "tst_flatpaksystem.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/IconSource.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace Wrangler;

class IconSourceTest : public QObject
{
    Q_OBJECT
    static void touch(const QString &path)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
  private Q_SLOTS:
    void desktopValues()
    {
        QTemporaryDir d;
        touch(d.filePath(QStringLiteral("a.png")));
        QCOMPARE(IconSource::fromDesktopValue(QStringLiteral("krita")), QStringLiteral("krita"));
        QCOMPARE(IconSource::fromDesktopValue(QString()), QString());
        QCOMPARE(QUrl(IconSource::fromDesktopValue(d.filePath(QStringLiteral("a.png")))).toLocalFile(),
                 d.filePath(QStringLiteral("a.png")));
        QVERIFY(IconSource::fromDesktopValue(d.filePath(QStringLiteral("missing.png"))).isEmpty());
        QCOMPARE(QUrl(IconSource::fromDesktopValue(QStringLiteral("${SNAP}/a.png"), d.path())).toLocalFile(),
                 d.filePath(QStringLiteral("a.png")));
    }
    void themeRootsPickScalableThenLargestRaster()
    {
        QTemporaryDir d;
        const QString base = d.path() + QStringLiteral("/icons/hicolor/");
        touch(base + QStringLiteral("48x48/apps/app.png"));
        touch(base + QStringLiteral("128x128/apps/app.png"));
        touch(base + QStringLiteral("1024x1024/apps/app.png")); // too big to be worth loading
        QVERIFY(IconSource::findInThemeRoots({d.path()}, QStringLiteral("app"))
                    .endsWith(QStringLiteral("128x128/apps/app.png")));
        touch(base + QStringLiteral("scalable/apps/app.svg"));
        QVERIFY(IconSource::findInThemeRoots({d.path()}, QStringLiteral("app")).endsWith(QStringLiteral("app.svg")));
        QVERIFY(IconSource::findInThemeRoots({d.path()}, QStringLiteral("other")).isEmpty());
        QVERIFY(IconSource::findInThemeRoots({d.path()}, QStringLiteral("../escape")).isEmpty());
    }
    void flatpakUsesTheDeployedFiles()
    {
        QTemporaryDir d;
        touch(d.path() + QStringLiteral("/files/share/icons/hicolor/256x256/apps/org.x.App.png"));
        QVERIFY(
            IconSource::forFlatpak(d.path(), QStringLiteral("org.x.App")).endsWith(QStringLiteral("org.x.App.png")));
        QVERIFY(IconSource::forFlatpak(d.path(), QStringLiteral("org.y.Other")).isEmpty());
        QVERIFY(IconSource::forFlatpak(QString(), QStringLiteral("org.x.App")).isEmpty());
    }
    void snapPrefersWhatSnapdReports()
    {
        QTemporaryDir d;
        touch(d.filePath(QStringLiteral("icon.svg")));
        QVERIFY(IconSource::forSnap(QStringLiteral("nosuchsnap"), d.filePath(QStringLiteral("icon.svg")), QString())
                    .endsWith(QStringLiteral("icon.svg")));
        // Nothing known: falls through to the desktop entry's name, or nothing at all.
        QCOMPARE(IconSource::forSnap(QStringLiteral("nosuchsnap"), QStringLiteral("/v2/icons/x/icon"),
                                     QStringLiteral("themename")),
                 QStringLiteral("themename"));
        QVERIFY(IconSource::forSnap(QStringLiteral("nosuchsnap"), QString(), QString()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(IconSourceTest)
#include "tst_iconsource.moc"

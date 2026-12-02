// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SettingsFile.h"

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

class SettingsFileTest : public QObject
{
    Q_OBJECT

    static void write(const QString &file, const QByteArray &text)
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    static QByteArray read(const QString &file)
    {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    // What an older Wrangler left in ~/.config/wranglerrc.
    static constexpr const char *kOld = "[AppImage]\n"
                                        "krita\\path=/home/u/Applications/krita.AppImage\n"
                                        "krita\\previous=/home/u/Applications/.wrangler-previous/krita.AppImage\n"
                                        "\n[AppImageLibrary]\npath=/home/u/Apps\n"
                                        "\n[Overrides]\nfirefox=Internet\n"
                                        "\n[Preferences]\nfetchScreenshots=false\n";

  private Q_SLOTS:
    void everythingMovesAndTheOldFileGoesWhenOnlyWranglerUsedIt()
    {
        QTemporaryDir dir;
        const QString legacy = dir.filePath(QStringLiteral("wranglerrc"));
        const QString target = dir.filePath(QStringLiteral("wrangler/settings.ini"));
        write(legacy, kOld);
        QCOMPARE(SettingsFile::migrate(legacy, target), SettingsFile::Migration::Moved);
        QVERIFY(!QFile::exists(legacy));
        QSettings s(target, QSettings::IniFormat);
        QCOMPARE(s.value(QStringLiteral("AppImage/krita/path")).toString(),
                 QStringLiteral("/home/u/Applications/krita.AppImage"));
        QCOMPARE(s.value(QStringLiteral("AppImage/krita/previous")).toString(),
                 QStringLiteral("/home/u/Applications/.wrangler-previous/krita.AppImage"));
        QCOMPARE(s.value(QStringLiteral("AppImageLibrary/path")).toString(), QStringLiteral("/home/u/Apps"));
        QCOMPARE(s.value(QStringLiteral("Overrides/firefox")).toString(), QStringLiteral("Internet"));
        QCOMPARE(s.value(QStringLiteral("Preferences/fetchScreenshots")).toBool(), false);
    }

    void whatKdeWroteStaysInTheOldFile()
    {
        QTemporaryDir dir;
        const QString legacy = dir.filePath(QStringLiteral("wranglerrc"));
        const QString target = dir.filePath(QStringLiteral("wrangler/settings.ini"));
        write(legacy, QByteArray("[General]\nsomeKdeKey[$e]=$HOME/x\n\n") + kOld + "\n[MainWindow]\nState=AAAA\n");
        QCOMPARE(SettingsFile::migrate(legacy, target), SettingsFile::Migration::Moved);
        const QByteArray left = read(legacy);
        QVERIFY(left.contains("[General]\nsomeKdeKey[$e]=$HOME/x"));
        QVERIFY(left.contains("[MainWindow]\nState=AAAA"));
        QVERIFY(!left.contains("AppImage"));
        QVERIFY(!left.contains("Overrides"));
        QVERIFY(!left.contains("Preferences"));
        QCOMPARE(QSettings(target, QSettings::IniFormat).value(QStringLiteral("Overrides/firefox")).toString(),
                 QStringLiteral("Internet"));
    }

    void anExistingNewFileIsNeverOverwritten()
    {
        QTemporaryDir dir;
        const QString legacy = dir.filePath(QStringLiteral("wranglerrc"));
        const QString target = dir.filePath(QStringLiteral("settings.ini"));
        write(legacy, kOld);
        write(target, "[Overrides]\nfirefox=Games\n");
        QCOMPARE(SettingsFile::migrate(legacy, target), SettingsFile::Migration::NotNeeded);
        QCOMPARE(read(legacy), QByteArray(kOld));
        QCOMPARE(read(target), QByteArray("[Overrides]\nfirefox=Games\n"));
    }

    void nothingToMove()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("settings.ini"));
        QCOMPARE(SettingsFile::migrate(dir.filePath(QStringLiteral("wranglerrc")), target),
                 SettingsFile::Migration::NotNeeded);
        QVERIFY(!QFile::exists(target));
    }

    void aTargetThatCannotBeWrittenLeavesTheOldFileAlone()
    {
        QTemporaryDir dir;
        const QString legacy = dir.filePath(QStringLiteral("wranglerrc"));
        write(legacy, kOld);
        write(dir.filePath(QStringLiteral("blocker")), "a file, not a folder");
        QCOMPARE(SettingsFile::migrate(legacy, dir.filePath(QStringLiteral("blocker/settings.ini"))),
                 SettingsFile::Migration::Failed);
        QCOMPARE(read(legacy), QByteArray(kOld));
    }
};

QTEST_GUILESS_MAIN(SettingsFileTest)
#include "tst_settingsfile.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "CoreTranslator.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

// The core says QObject::tr("..."); with the translator installed it must come out of the KI18n catalogue.
class TranslationTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void coreStringsAreTranslatedThroughKI18n()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("msgfmt")).isEmpty()) {
            QSKIP("msgfmt is not installed");
        }
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("locale/xx/LC_MESSAGES")));
        const QString po = dir.filePath(QStringLiteral("xx.po"));
        QFile f(po);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("msgid \"\"\nmsgstr \"\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n\"Language: xx\\n\"\n"
                "\"Plural-Forms: nplurals=2; plural=(n != 1);\\n\"\n\n"
                "msgid \"Removed %1\"\nmsgstr \"Entfernt %1\"\n\n"
                "msgid \"Never translated\"\nmsgstr \"\"\n");
        f.close();
        QCOMPARE(QProcess::execute(
                     QStringLiteral("msgfmt"),
                     {QStringLiteral("-o"), dir.filePath(QStringLiteral("locale/xx/LC_MESSAGES/wrangler.mo")), po}),
                 0);
        qputenv("XDG_DATA_DIRS", dir.path().toUtf8());
        QStandardPaths::setTestModeEnabled(false);

        KLocalizedString::setApplicationDomain("wrangler");
        KLocalizedString::setLanguages({QStringLiteral("xx")});
        CoreTranslator t;
        QCoreApplication::installTranslator(&t);

        QCOMPARE(QObject::tr("Removed %1").arg(QStringLiteral("krita")), QStringLiteral("Entfernt krita"));
        // Untranslated strings fall back to the English source.
        QCOMPARE(QObject::tr("Never translated"), QStringLiteral("Never translated"));
        QCOMPARE(QObject::tr("Not in the catalogue"), QStringLiteral("Not in the catalogue"));
        // A class context works the same way as QObject's.
        QCOMPARE(tr("Removed %1").arg(QStringLiteral("x")), QStringLiteral("Entfernt x"));
        QCoreApplication::removeTranslator(&t);
    }
};

QTEST_GUILESS_MAIN(TranslationTest)
#include "tst_translation.moc"

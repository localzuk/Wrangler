// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/AboutInfo.h"

#include <KAboutData>

#include <QTest>

class AboutTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void everyComponentAndServiceHasALinkAndTheLinkedLibrariesTheirVersions()
    {
        KAboutData about(QStringLiteral("wrangler"), QStringLiteral("Wrangler"), QStringLiteral("0"));
        Wrangler::addAboutComponents(about);
        QStringList names;
        for (const KAboutComponent &c : about.components()) {
            names << c.name();
            QVERIFY2(c.webAddress().startsWith(QLatin1String("https://")), qPrintable(c.name()));
            QVERIFY2(!c.description().isEmpty(), qPrintable(c.name()));
        }
        QCOMPARE(names.removeDuplicates(), 0);
        // What the build links reports its own version.
        for (const QString &lib : {QStringLiteral("libalpm"), QStringLiteral("libflatpak"), QStringLiteral("AppStream"),
                                   QStringLiteral("Graphviz"), QStringLiteral("libyaml"), QStringLiteral("SQLite")}) {
            const auto it = std::find_if(about.components().cbegin(), about.components().cend(),
                                         [&](const KAboutComponent &c) { return c.name() == lib; });
            QVERIFY2(it != about.components().cend(), qPrintable(lib));
            QVERIFY2(!it->version().isEmpty(), qPrintable(lib));
        }
        QVERIFY(!about.credits().isEmpty());
        for (const KAboutPerson &p : about.credits()) {
            QVERIFY2(p.webAddress().startsWith(QLatin1String("https://")), qPrintable(p.name()));
        }
    }
};

QTEST_GUILESS_MAIN(AboutTest)
#include "tst_about.moc"

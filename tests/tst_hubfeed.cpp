// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/HubFeed.h"

#include <QTemporaryDir>
#include <QTest>

using namespace Wrangler;

class HubFeedTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void iconAddressesAreBuiltFromPlainRelativePaths()
    {
        QCOMPARE(hubIconUrl(QStringLiteral("Foo/icons/512x512/foo.png")),
                 QStringLiteral("https://appimage.github.io/database/Foo/icons/512x512/foo.png"));
        QCOMPARE(hubIconUrl(QStringLiteral("My App/icon.svg")),
                 QStringLiteral("https://appimage.github.io/database/My%20App/icon.svg"));
        // Nothing that could point elsewhere, climb out of the folder, or is not an image.
        QVERIFY(hubIconUrl(QStringLiteral("../etc/passwd.png")).isEmpty());
        QVERIFY(hubIconUrl(QStringLiteral("/abs/icon.png")).isEmpty());
        QVERIFY(hubIconUrl(QStringLiteral("https://evil.example/x.png")).isEmpty());
        QVERIFY(hubIconUrl(QStringLiteral("a\\b.png")).isEmpty());
        QVERIFY(hubIconUrl(QStringLiteral("Foo/readme.txt")).isEmpty());
        QVERIFY(hubIconUrl(QString()).isEmpty());
    }
    void feedEntriesCarryTheFirstUsableIcon()
    {
        const QByteArray feed = R"({"items":[
          {"name":"A","icons":["A/icons/256x256/a.png"],"categories":["Graphics"]},
          {"name":"B","icons":["../bad.png","B/icon.svg"]},
          {"name":"C"}]})";
        const auto e = parseHubFeed(feed);
        QCOMPARE(e.size(), 3);
        QCOMPARE(e.at(0).icon, QStringLiteral("https://appimage.github.io/database/A/icons/256x256/a.png"));
        QCOMPARE(e.at(1).icon, QStringLiteral("https://appimage.github.io/database/B/icon.svg"));
        QVERIFY(e.at(2).icon.isEmpty());
    }
    void cacheKeepsOnlyOurOwnHostsIcons()
    {
        QTemporaryDir d;
        const QString file = d.filePath(QStringLiteral("hub.json"));
        QList<CatalogEntry> in = parseHubFeed(R"({"items":[{"name":"A","icons":["A/i.png"]}]})");
        QVERIFY(saveHubCache(file, in));
        QCOMPARE(loadHubCache(file).first().icon, in.first().icon);
        // A cache file edited to point at another host is not trusted.
        in.first().icon = QStringLiteral("https://evil.example/i.png");
        QVERIFY(saveHubCache(file, in));
        QVERIFY(loadHubCache(file).first().icon.isEmpty());
    }
};

QTEST_GUILESS_MAIN(HubFeedTest)
#include "tst_hubfeed.moc"

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FakeServers.h"
#include "updates/NewsFeed.h"

#include <QSignalSpy>
#include <QtTest>

using namespace Wrangler;

class NewsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void parsesRssLikeTheArchFeed()
    {
        const QByteArray xml =
            "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel><title>Arch Linux: Recent news updates</title>\n"
            "            <item><title>Plasma 6.3 and manual intervention "
            "required</title><link>https://archlinux.org/news/plasma-6-3/</link>\n"
            "            <description>&lt;p&gt;Before upgrading, remove &lt;code&gt;foo&lt;/code&gt; by "
            "hand.&lt;/p&gt;</description><pubDate>Wed, 12 Nov 2026 10:00:00 +0000</pubDate></item>\n"
            "            <item><title>Mirror "
            "news</title><link>https://archlinux.org/news/mirrors/</link><description>Nothing to "
            "do.</description><pubDate>Mon, 03 Nov 2026 08:30:00 +0000</pubDate></item>\n"
            "            </channel></rss>";
        const QList<NewsItem> items = parseNewsFeed(xml, QStringLiteral("Arch Linux"));
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).title, QStringLiteral("Plasma 6.3 and manual intervention required"));
        QCOMPARE(items.at(0).link, QStringLiteral("https://archlinux.org/news/plasma-6-3/"));
        QCOMPARE(items.at(0).source, QStringLiteral("Arch Linux"));
        QVERIFY(items.at(0).manualIntervention);
        QVERIFY(!items.at(0).summary.contains(QLatin1Char('<'))); // markup stripped
        QVERIFY(items.at(0).summary.contains(QStringLiteral("remove foo by hand")));
        QCOMPARE(items.at(0).date.toUTC().date(), QDate(2026, 11, 12));
        QVERIFY(!items.at(1).manualIntervention);
    }

    void parsesAtomToo()
    {
        const QByteArray xml =
            "<feed xmlns=\"http://www.w3.org/2005/Atom\"><entry><title>Kernel update</title>\n"
            "            <link href=\"https://example.org/k\"/><updated>2026-11-10T12:00:00Z</updated><summary>Reboot "
            "afterwards.</summary></entry></feed>";
        const QList<NewsItem> items = parseNewsFeed(xml, QStringLiteral("X"));
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.first().link, QStringLiteral("https://example.org/k"));
        QCOMPARE(items.first().date.toUTC().date(), QDate(2026, 11, 10));
        QVERIFY(parseNewsFeed("<html>not a feed</html>", QStringLiteral("X")).isEmpty());
        QVERIFY(parseNewsFeed("", QStringLiteral("X")).isEmpty());
    }

    void manualInterventionIsDetectedConservativelyButNotEverywhere()
    {
        QVERIFY(looksLikeManualIntervention(QStringLiteral("glibc 2.40 requires manual intervention"), {}));
        QVERIFY(
            looksLikeManualIntervention(QStringLiteral("News"), QStringLiteral("Action required before upgrading")));
        QVERIFY(!looksLikeManualIntervention(QStringLiteral("New wallpaper"), QStringLiteral("Pretty pictures")));
    }

    void fetchesSeveralFeedsMergesNewestFirstAndReportsTheOnesThatFail()
    {
        fakes::FakeServer srv;
        srv.routes[QStringLiteral("/a")] = {200, "application/xml",
                                            "<rss><channel><item><title>Old A</title><pubDate>Mon, 03 Nov 2026 "
                                            "08:30:00 +0000</pubDate></item></channel></rss>"};
        srv.routes[QStringLiteral("/b")] = {200, "application/xml",
                                            "<rss><channel><item><title>New B</title><pubDate>Wed, 12 Nov 2026 "
                                            "10:00:00 +0000</pubDate></item></channel></rss>"};
        srv.routes[QStringLiteral("/broken")] = {200, "text/html", "<html></html>"};
        NewsClient client;
        QSignalSpy done(&client, &NewsClient::fetched);
        client.fetch({{QStringLiteral("A"), srv.base() + QStringLiteral("/a")},
                      {QStringLiteral("B"), srv.base() + QStringLiteral("/b")},
                      {QStringLiteral("C"), srv.base() + QStringLiteral("/broken")},
                      {QStringLiteral("D"), srv.base() + QStringLiteral("/missing")},
                      {QStringLiteral("E"), QStringLiteral("http://example.org/plain-http")}});
        QVERIFY(done.wait(15000));
        const auto items = done.first().at(0).value<QList<NewsItem>>();
        const QStringList errors = done.first().at(1).toStringList();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).title, QStringLiteral("New B")); // newest first, whichever feed it came from
        QCOMPARE(items.at(1).title, QStringLiteral("Old A"));
        QCOMPARE(errors.size(), 3); // unreadable, 404 and the plain-http one that is refused
        QVERIFY(errors.join(QLatin1Char(' ')).contains(QStringLiteral("refusing")));
        QVERIFY(!srv.requested.contains(QStringLiteral("GET /plain-http")));
    }

    void defaultFeedsAreHttpsAndNamed()
    {
        const auto feeds = NewsClient::defaultFeeds();
        QCOMPARE(feeds.size(), 2);
        for (const auto &f : feeds) {
            QVERIFY(f.url.startsWith(QStringLiteral("https://")));
            QVERIFY(!f.name.isEmpty());
        }
    }
};

QTEST_GUILESS_MAIN(NewsTest)
#include "tst_news.moc"

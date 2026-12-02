// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"
#include "catalog/AppDetails.h"
#include "catalog/CatalogIndex.h"
#include "catalog/CatalogService.h"
#include "catalog/SnapCatalog.h"
#include "model/AppDetailsService.h"
#include "model/Preferences.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace Wrangler;

namespace
{
const char *kMetainfo = R"(<?xml version="1.0" encoding="UTF-8"?>
<component type="desktop-application">
  <id>org.example.Paint</id>
  <name>Paint</name>
  <summary>Paint pictures</summary>
  <developer id="org.example"><name>Example Team</name></developer>
  <description>
    <p>Paint is a <em>simple</em> painting program.</p>
    <ul><li>Brushes</li><li>Layers &amp; masks</li></ul>
  </description>
  <url type="homepage">https://example.org/paint</url>
  <url type="bugtracker">https://example.org/paint/bugs</url>
  <url type="donation">https://example.org/donate</url>
  <url type="vcs-browser">https://git.example.org/paint</url>
  <url type="contact">mailto:paint@example.org</url>
  <screenshots>
    <screenshot type="default">
      <caption>The main window</caption>
      <image type="source" width="1920" height="1080">https://example.org/shot1.png</image>
      <image type="thumbnail" width="224" height="126">https://example.org/shot1-224.png</image>
      <image type="thumbnail" width="624" height="351">https://example.org/shot1-624.png</image>
      <image type="thumbnail" width="1248" height="702">https://example.org/shot1-1248.png</image>
    </screenshot>
    <screenshot>
      <image type="source">https://example.org/shot2.png</image>
    </screenshot>
  </screenshots>
</component>)";
} // namespace

class AppDetailsTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;

  private Q_SLOTS:
    void descriptionKeepsParagraphsAndListsOnly()
    {
        QCOMPARE(appStreamDescriptionToRichText(QStringLiteral("<p>One</p><ul><li>a</li><li>b</li></ul>")),
                 QStringLiteral("<p>One</p><ul><li>a</li><li>b</li></ul>"));
        QCOMPARE(appStreamDescriptionToRichText(QStringLiteral("<p>Use <em>this</em> and <code>that</code></p>")),
                 QStringLiteral("<p>Use <i>this</i> and <code>that</code></p>"));
        // Anything else is dropped and its text escaped: no links, images or styles from a catalogue.
        const QString hostile = appStreamDescriptionToRichText(
            QStringLiteral("<p>Hi <a href=\"https://evil\">click</a><img src=\"x\"/> &lt;b&gt;bold&lt;/b&gt;</p>"));
        QVERIFY(!hostile.contains(QStringLiteral("<a")));
        QVERIFY(!hostile.contains(QStringLiteral("<img")));
        QVERIFY(!hostile.contains(QStringLiteral("<b>")));
        QVERIFY(hostile.contains(QStringLiteral("click")));
        QVERIFY(hostile.contains(QStringLiteral("&lt;b&gt;")));
        // Plain text (some catalogues carry it) becomes escaped paragraphs; nothing becomes nothing.
        QCOMPARE(appStreamDescriptionToRichText(QStringLiteral("First & best\n\nSecond <one>")),
                 QStringLiteral("<p>First &amp; best</p><p>Second &lt;one&gt;</p>"));
        QCOMPARE(appStreamDescriptionToRichText(QStringLiteral("Bare text")), QStringLiteral("<p>Bare text</p>"));
        QVERIFY(appStreamDescriptionToRichText(QStringLiteral("  ")).isEmpty());
    }

    void metainfoGivesScreenshotsLinksAndDeveloper()
    {
        const AppDetails d = appDetailsFromMetainfo(QString::fromUtf8(kMetainfo));
        QCOMPARE(d.appstreamId, QStringLiteral("org.example.Paint"));
        QCOMPARE(d.developer, QStringLiteral("Example Team"));
        QVERIFY(d.description.contains(QStringLiteral("simple")));
        QCOMPARE(d.screenshots.size(), 2);
        // The smallest thumbnail that is at least 300 px wide for the gallery, the source to enlarge.
        QCOMPARE(d.screenshots.at(0).thumbnail, QStringLiteral("https://example.org/shot1-624.png"));
        QCOMPARE(d.screenshots.at(0).image, QStringLiteral("https://example.org/shot1.png"));
        QCOMPARE(d.screenshots.at(0).caption, QStringLiteral("The main window"));
        QCOMPARE(d.screenshots.at(1).thumbnail, QStringLiteral("https://example.org/shot2.png"));
        // Web links only: a mailto: contact is not offered as a link to open.
        QStringList kinds;
        for (const AppLink &l : d.links) {
            kinds << l.kind;
        }
        QCOMPARE(kinds, (QStringList{QStringLiteral("homepage"), QStringLiteral("bugtracker"),
                                     QStringLiteral("vcs-browser"), QStringLiteral("donation")}));
    }

    void variantListsLinksInOrderWithLabelsAndIcons()
    {
        AppDetails d;
        d.description = QStringLiteral("<p>x</p>");
        d.links = {{QStringLiteral("donation"), QStringLiteral("https://d")},
                   {QStringLiteral("homepage"), QStringLiteral("https://h")}};
        const QVariantList links = d.toVariant().value(QStringLiteral("links")).toList();
        QCOMPARE(links.size(), 2);
        QCOMPARE(links.at(0).toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("homepage"));
        QCOMPARE(links.at(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Homepage"));
        QCOMPARE(links.at(1).toMap().value(QStringLiteral("icon")).toString(), QStringLiteral("help-donate"));
        QVERIFY(d.toVariant().value(QStringLiteral("found")).toBool());
        QVERIFY(!AppDetails().toVariant().value(QStringLiteral("found")).toBool());
    }

    void jsonRoundTrips()
    {
        const AppDetails d = appDetailsFromMetainfo(QString::fromUtf8(kMetainfo));
        QCOMPARE(AppDetails::screenshotsFromJson(d.screenshotsJson()), d.screenshots);
        QCOMPARE(AppDetails::linksFromJson(d.linksJson()), d.links);
        QVERIFY(AppDetails().screenshotsJson().isEmpty());
    }

    // The index keeps both catalogues' versions; a page asks for the one that matches its source first.
    void indexKeepsDetailsPerCatalogue()
    {
        const QString path = dir.filePath(QStringLiteral("catalog.sqlite"));
        CatalogIndex::BuildOptions o;
        o.readPacman = false;
        o.readAppStream = false;
        AppDetails distro = appDetailsFromMetainfo(QString::fromUtf8(kMetainfo));
        AppDetails flathub = distro;
        flathub.flatpak = true;
        flathub.description = QStringLiteral("<p>From Flathub</p>");
        o.extraDetails = {distro, flathub};
        QVERIFY(CatalogIndex::rebuild(path, o));
        const CatalogIndex index(path);
        QCOMPARE(index.details(QStringLiteral("org.example.Paint"), false).description, distro.description);
        QCOMPARE(index.details(QStringLiteral("org.example.Paint.desktop"), true).description,
                 QStringLiteral("<p>From Flathub</p>"));
        QCOMPARE(index.details(QStringLiteral("org.example.Paint"), false).screenshots, distro.screenshots);
        QVERIFY(index.details(QStringLiteral("org.example.Missing")).isEmpty());
        QVERIFY(index.details(QString()).isEmpty());
    }

    void serviceAnswersOffTheUiThreadAndRemembers()
    {
        Preferences prefs(dir.filePath(QStringLiteral("rc")));
        AppDetailsService svc(nullptr, &prefs);
        QThread *ui = QThread::currentThread();
        int asked = 0;
        bool onUi = false;
        svc.setDetailsSource([&](const QString &id, bool) {
            ++asked;
            onUi = onUi || QThread::currentThread() == ui;
            AppDetails d;
            d.appstreamId = id;
            d.description = QStringLiteral("<p>Hello</p>");
            return d;
        });
        svc.setPermissionsSource(
            [](const QString &) { return QStringLiteral("[Context]\nshared=network;\nfilesystems=home;\n"); });
        QSignalSpy ready(&svc, &AppDetailsService::detailsReady);
        svc.request(QStringLiteral("k1"), QStringLiteral("org.example.Paint"), true,
                    QStringLiteral("app/org.example.Paint/x86_64/stable@system"));
        QCOMPARE(ready.count(), 0);
        QVERIFY(ready.wait(5000));
        QVERIFY(!onUi);
        QCOMPARE(ready.first().at(0).toString(), QStringLiteral("k1"));
        const QVariantMap d = ready.first().at(1).toMap();
        QCOMPARE(d.value(QStringLiteral("description")).toString(), QStringLiteral("<p>Hello</p>"));
        QVERIFY(d.value(QStringLiteral("permissionsKnown")).toBool());
        QCOMPARE(d.value(QStringLiteral("permissions")).toList().size(), 2);
        // The same question again is answered from memory, at once.
        svc.request(QStringLiteral("k2"), QStringLiteral("org.example.Paint"), true,
                    QStringLiteral("app/org.example.Paint/x86_64/stable@system"));
        QCOMPARE(ready.count(), 2);
        QCOMPARE(asked, 1);
    }

    void snapStorePageGivesDescriptionScreenshotsAndLinks()
    {
        const auto arr = [](std::initializer_list<QJsonValue> v) { return QJsonArray(v); };
        const QJsonObject snap{
            {QStringLiteral("name"), QStringLiteral("paint")},
            {QStringLiteral("description"),
             QStringLiteral("Paint pictures <fast>.\nStill the first paragraph.\n\nFeatures:\n* Brushes\n"
                            "* Layers & masks\n  that wrap\n")},
            {QStringLiteral("publisher"),
             QJsonObject{{QStringLiteral("display-name"), QStringLiteral("Example Team")}}},
            {QStringLiteral("media"),
             arr({QJsonObject{{QStringLiteral("type"), QStringLiteral("icon")},
                              {QStringLiteral("url"), QStringLiteral("https://example.org/icon.png")}},
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("screenshot")},
                              {QStringLiteral("url"), QStringLiteral("https://example.org/s1.png")}},
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("screenshot")},
                              {QStringLiteral("url"), QStringLiteral("file:///etc/passwd")}}})},
            {QStringLiteral("website"), QStringLiteral("https://example.org/old")},
            {QStringLiteral("contact"), QStringLiteral("mailto:paint@example.org")},
            {QStringLiteral("links"),
             QJsonObject{{QStringLiteral("website"), arr({QStringLiteral("https://example.org/paint")})},
                         {QStringLiteral("issues"), arr({QStringLiteral("https://example.org/bugs")})},
                         {QStringLiteral("source"), arr({QStringLiteral("https://git.example.org/paint")})}}}};
        const QByteArray json =
            QJsonDocument(QJsonObject{{QStringLiteral("result"), arr({snap})}}).toJson(QJsonDocument::Compact);
        const AppDetails d = parseSnapDetails(json);
        QCOMPARE(d.developer, QStringLiteral("Example Team"));
        QCOMPARE(d.screenshots.size(), 1);
        QCOMPARE(d.screenshots.first().image, QStringLiteral("https://example.org/s1.png"));
        QCOMPARE(appStreamDescriptionToRichText(d.description),
                 QStringLiteral("<p>Paint pictures &lt;fast&gt;. Still the first paragraph.</p><p>Features:</p>"
                                "<ul><li>Brushes</li><li>Layers &amp; masks that wrap</li></ul>"));
        QCOMPARE(d.links.size(), 3); // the mailto contact is not a web address
        QCOMPARE(d.links.first().kind, QStringLiteral("homepage"));
        QCOMPARE(d.links.first().url, QStringLiteral("https://example.org/paint")); // the newer links win
        QVERIFY(parseSnapDetails(QByteArray()).isEmpty());
    }

    void serviceFallsBackToTheSnapStore()
    {
        Preferences prefs(dir.filePath(QStringLiteral("rc2")));
        AppDetailsService svc(nullptr, &prefs);
        svc.setDetailsSource([](const QString &, bool) { return AppDetails(); });
        QString asked;
        svc.setSnapSource([&asked](const QString &name) {
            asked = name;
            AppDetails d;
            d.description = QStringLiteral("<p>From the store</p>");
            return d;
        });
        QSignalSpy ready(&svc, &AppDetailsService::detailsReady);
        svc.request(QStringLiteral("k"), QString(), false, QString(), QStringLiteral("paint"));
        QVERIFY(ready.wait(5000));
        QCOMPARE(asked, QStringLiteral("paint"));
        QVERIFY(ready.first().at(1).toMap().value(QStringLiteral("found")).toBool());
    }

    void screenshotsFollowTheSetting()
    {
        Preferences prefs(dir.filePath(QStringLiteral("rc2")));
        AppDetailsService svc(nullptr, &prefs);
        QVERIFY(svc.screenshotsAllowed()); // on by default, like Discover
        QSignalSpy changed(&svc, &AppDetailsService::screenshotsAllowedChanged);
        prefs.setFetchScreenshots(false);
        QCOMPARE(changed.count(), 1);
        QVERIFY(!svc.screenshotsAllowed());
        QVERIFY(!Preferences(dir.filePath(QStringLiteral("rc2"))).fetchScreenshots()); // and it is kept
    }

    void fakeBackendHasDetailsToShow()
    {
        const AppDetails d = FakeBackend::appDetails(QStringLiteral("org.kde.krita"), false);
        QVERIFY(!d.description.isEmpty());
        QCOMPARE(d.screenshots.size(), 3);
        QVERIFY(QUrl(d.screenshots.first().image).isLocalFile());
        QVERIFY(QFileInfo::exists(QUrl(d.screenshots.first().image).toLocalFile())); // drawn here, not downloaded
        QVERIFY(FakeBackend::appDetails(QStringLiteral("nothing"), false).isEmpty());
        QVERIFY(!FakeBackend::flatpakPermissions(QStringLiteral("org.videolan.VLC")).isEmpty());
    }

    // The icons links come with are named in C++, where the UI audit does not look: check them here.
    void linkIconsExistInBreeze()
    {
        if (!QDir(QStringLiteral("/usr/share/icons/breeze")).exists()) {
            QSKIP("the Breeze icon theme is not installed");
        }
        for (const QString &kind : appLinkKinds()) {
            const QString icon = appLinkIcon(kind);
            bool found = false;
            for (const char *sub : {"actions", "apps", "places", "status", "categories", "devices", "preferences"}) {
                for (const char *size : {"16", "22", "24", "32"}) {
                    found = found || QFileInfo::exists(QStringLiteral("/usr/share/icons/breeze/%1/%2/%3.svg")
                                                           .arg(QLatin1String(sub), QLatin1String(size), icon));
                }
            }
            QVERIFY2(found, qPrintable(icon));
        }
    }
};

QTEST_MAIN(AppDetailsTest) // the fake screenshots are drawn with fonts
#include "tst_appdetails.moc"

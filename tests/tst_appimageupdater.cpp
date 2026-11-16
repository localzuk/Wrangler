// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppImageFixtures.h"
#include "appimage/AppImageUpdater.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
using fixtures::elfStub;

// A tiny HTTP/1.1 server: path -> (status, content type, body).
class FakeServer : public QObject
{
  public:
    struct Reply {
        int status = 200;
        QByteArray type = "application/octet-stream";
        QByteArray body;
    };
    QHash<QString, Reply> routes;
    QStringList requested;
    QTcpServer server;

    FakeServer()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, s, [this, s] {
                    const QByteArray req = s->readAll();
                    const QList<QByteArray> parts = req.left(req.indexOf("\r\n")).split(' ');
                    if (parts.size() < 2) {
                        s->disconnectFromHost();
                        return;
                    }
                    const QString path = QString::fromLatin1(parts[1]);
                    requested << QString::fromLatin1(parts[0]) + QLatin1Char(' ') + path;
                    const Reply r = routes.value(path, Reply{404, "text/plain", "nope"});
                    const bool head = parts[0] == "HEAD";
                    s->write("HTTP/1.1 " + QByteArray::number(r.status) + " X\r\nContent-Type: " + r.type +
                             "\r\nContent-Length: " + QByteArray::number(r.body.size()) +
                             "\r\nConnection: close\r\n\r\n");
                    if (!head) {
                        s->write(r.body);
                    }
                    s->disconnectFromHost();
                });
            }
        });
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
};
} // namespace

class AppImageUpdaterTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_root;
    int m_n = 0;

    QByteArray buildImage(const QByteArray &updInfo, const QByteArray &payload)
    {
        const QString work = m_root.path() + QStringLiteral("/sq%1").arg(++m_n);
        QDir().mkpath(work + QStringLiteral("/usr/share/applications"));
        QFile d(work + QStringLiteral("/usr/share/applications/a.desktop"));
        d.open(QIODevice::WriteOnly);
        d.write("[Desktop Entry]\nType=Application\nName=Net App\nExec=AppRun\nIcon=x\n");
        d.close();
        QFile p(work + QStringLiteral("/payload"));
        p.open(QIODevice::WriteOnly);
        p.write(payload);
        p.close();
        QProcess mk;
        mk.start(QStringLiteral("mksquashfs"), {work, work + QStringLiteral(".sqfs"), QStringLiteral("-noappend"),
                                                QStringLiteral("-quiet"), QStringLiteral("-no-progress")});
        mk.waitForFinished(30000);
        QFile s(work + QStringLiteral(".sqfs"));
        s.open(QIODevice::ReadOnly);
        return elfStub(updInfo) + s.readAll();
    }

    QString install(const QString &dir, const QString &name, const QByteArray &bytes)
    {
        QDir().mkpath(dir);
        QFile f(dir + QLatin1Char('/') + name);
        f.open(QIODevice::WriteOnly);
        f.write(bytes);
        return f.fileName();
    }

  private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("mksquashfs")).isEmpty()) {
            QSKIP("squashfs-tools not installed");
        }
    }

    void parsesUpdateInformation()
    {
        const UpdateInfo gh =
            parseUpdateInfo(QStringLiteral("gh-releases-zsync|me|proj|latest|Proj-*x86_64.AppImage.zsync"));
        QCOMPARE(gh.kind, UpdateInfo::GitHubReleases);
        QCOMPARE(gh.user, QStringLiteral("me"));
        QCOMPARE(gh.repo, QStringLiteral("proj"));
        QCOMPARE(gh.tag, QStringLiteral("latest"));
        QCOMPARE(gh.assetGlob, QStringLiteral("Proj-*x86_64.AppImage.zsync"));
        const UpdateInfo z = parseUpdateInfo(QStringLiteral("zsync|https://example.org/App.AppImage.zsync"));
        QCOMPARE(z.kind, UpdateInfo::Zsync);
        QCOMPARE(z.zsyncUrl, QStringLiteral("https://example.org/App.AppImage.zsync"));
        QCOMPARE(parseUpdateInfo(QStringLiteral("bintray-zsync|a|b")).kind, UpdateInfo::None);
        QCOMPARE(parseUpdateInfo(QString()).kind, UpdateInfo::None);
    }

    void checksAndInstallsAGitHubReleaseUpdate()
    {
        FakeServer srv;
        const QByteArray upd = "gh-releases-zsync|me|proj|latest|Proj-*.AppImage.zsync";
        const QByteArray v1 = buildImage(upd, "version one");
        const QByteArray v2 = buildImage(upd, "version two, a bit longer so the size differs");

        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/gh"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("Proj-1.AppImage"), v1);
        QFile::setPermissions(app, QFile::permissions(app) | QFile::ExeOwner);
        QVERIFY(mgr.addToMenu(app).ok);

        auto asset = [&](const QString &name, const QString &path, qint64 size) {
            QJsonObject o;
            o[QStringLiteral("name")] = name;
            o[QStringLiteral("browser_download_url")] = QString(srv.base() + path);
            o[QStringLiteral("size")] = double(size);
            return o;
        };
        QJsonObject rel;
        rel[QStringLiteral("tag_name")] = QStringLiteral("v2");
        rel[QStringLiteral("assets")] =
            QJsonArray{asset(QStringLiteral("Proj-2.AppImage.zsync"), QStringLiteral("/dl/Proj-2.AppImage.zsync"), 10),
                       asset(QStringLiteral("Proj-2.AppImage"), QStringLiteral("/dl/Proj-2.AppImage"), v2.size())};
        srv.routes[QStringLiteral("/repos/me/proj/releases/latest")] = {200, "application/json",
                                                                        QJsonDocument(rel).toJson()};
        srv.routes[QStringLiteral("/dl/Proj-2.AppImage")] = {200, "application/octet-stream", v2};

        AppImageUpdater up(mgr);
        up.setApiBase(srv.base());
        QSignalSpy checked(&up, &AppImageUpdater::checked);
        up.check(app);
        QVERIFY(checked.wait(5000));
        const auto c = checked.first().at(1).value<UpdateCheck>();
        QVERIFY2(c.ok, qPrintable(c.error));
        QVERIFY(c.available);
        QCOMPARE(c.latestName, QStringLiteral("Proj-2.AppImage")); // not the .zsync file
        QCOMPARE(c.tag, QStringLiteral("v2"));

        QSignalSpy done(&up, &AppImageUpdater::updated);
        up.update(app, c);
        QVERIFY(done.wait(10000));
        const auto r = done.first().at(1).value<OpResult>();
        QVERIFY2(r.ok, qPrintable(r.message));
        const QString app2 = paths.library + QStringLiteral("/Proj-2.AppImage");
        QCOMPARE(r.path, app2);
        QVERIFY(QFile::exists(app2) && !QFile::exists(app));
        QVERIFY(mgr.state(app2).inMenu);
        QVERIFY(!mgr.previousVersion(app2).isEmpty());
        QVERIFY(QDir(paths.updateDir()).entryList(QDir::Files).isEmpty()); // no .part left behind

        // Asking again: we now know exactly what we installed, so there is nothing newer.
        checked.clear();
        up.check(app2);
        QVERIFY(checked.wait(5000));
        QVERIFY(!checked.first().at(1).value<UpdateCheck>().available);

        QVERIFY(mgr.rollback(app2).ok);
        QVERIFY(QFile::exists(app));
    }

    void aFailedDownloadLeavesTheInstalledVersionAlone()
    {
        FakeServer srv;
        const QByteArray upd = "gh-releases-zsync|me|proj|latest|Proj-*.AppImage.zsync";
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/bad"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("Proj-1.AppImage"), buildImage(upd, "v1"));

        // The "release" turns out to be an HTML error page, not an AppImage.
        srv.routes[QStringLiteral("/dl/Proj-2.AppImage")] = {200, "text/html", "<html>rate limited</html>"};
        AppImageUpdater up(mgr);
        UpdateCheck c;
        c.ok = c.available = true;
        c.latestName = QStringLiteral("Proj-2.AppImage");
        c.downloadUrl = srv.base() + QStringLiteral("/dl/Proj-2.AppImage");
        c.size = 25;
        QSignalSpy done(&up, &AppImageUpdater::updated);
        up.update(app, c);
        QVERIFY(done.wait(10000));
        QVERIFY(!done.first().at(1).value<OpResult>().ok);
        QVERIFY(QFile::exists(app));
        QVERIFY(mgr.previousVersion(app).isEmpty());
        QVERIFY(QDir(paths.updateDir()).entryList(QDir::Files).isEmpty());

        // 404 as well.
        done.clear();
        c.downloadUrl = srv.base() + QStringLiteral("/missing");
        up.update(app, c);
        QVERIFY(done.wait(10000));
        QVERIFY(!done.first().at(1).value<OpResult>().ok);
        QVERIFY(QFile::exists(app));
    }

    void refusesUnsafeTargets()
    {
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/unsafe"));
        AppImageManager mgr(paths);
        AppImageUpdater up(mgr);
        QSignalSpy done(&up, &AppImageUpdater::updated);
        UpdateCheck c;
        c.latestName = QStringLiteral("../../evil.AppImage");
        c.downloadUrl = QStringLiteral("https://example.org/x");
        up.update(QStringLiteral("/nonexistent"), c);
        QCOMPARE(done.count(), 1);
        QVERIFY(!done.first().at(1).value<OpResult>().ok);

        done.clear();
        c.latestName = QStringLiteral("ok.AppImage");
        c.downloadUrl = QStringLiteral("http://example.org/plain-http");
        up.update(QStringLiteral("/nonexistent"), c);
        QCOMPARE(done.count(), 1);
        QVERIFY(!done.first().at(1).value<OpResult>().ok);
    }

    void zsyncUpdatesAreChecked()
    {
        FakeServer srv;
        const QByteArray v1 = buildImage("zsync|" + srv.base().toUtf8() + "/App.AppImage.zsync", "one");
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/zs"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("App.AppImage"), v1);
        srv.routes[QStringLiteral("/App.AppImage")] = {200, "application/octet-stream", v1 + "more bytes"};

        AppImageUpdater up(mgr);
        QSignalSpy checked(&up, &AppImageUpdater::checked);
        up.check(app);
        QVERIFY(checked.wait(5000));
        const auto c = checked.first().at(1).value<UpdateCheck>();
        QVERIFY2(c.ok, qPrintable(c.error));
        QVERIFY(c.available);
        QCOMPARE(c.latestName, QStringLiteral("App.AppImage"));
        QVERIFY(srv.requested.contains(QStringLiteral("HEAD /App.AppImage")));
    }

    void zsyncHeaderGivesLengthAndChecksum()
    {
        const ZsyncHeader h = parseZsyncHeader("zsync: 0.6.2\nFilename: App.AppImage\nLength: 1234\nURL: "
                                               "App-2.AppImage\nSHA-1: ABCDEF\n\n\x01\x02binary");
        QVERIFY(h.ok);
        QCOMPARE(h.length, 1234);
        QCOMPARE(h.url, QStringLiteral("App-2.AppImage"));
        QCOMPARE(h.sha1, QStringLiteral("abcdef"));
        QVERIFY(!parseZsyncHeader("<html>not found</html>").ok);
        QVERIFY(!parseZsyncHeader("zsync: 0.6.2\nLength: 12").ok); // header never ended
    }

    void aZsyncUpdateMustMatchItsChecksum()
    {
        FakeServer srv;
        const QByteArray v1 = buildImage("zsync|" + srv.base().toUtf8() + "/App.AppImage.zsync", "one");
        const QByteArray v2 = buildImage("zsync|" + srv.base().toUtf8() + "/App.AppImage.zsync", "two, longer");
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/zsum"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("App.AppImage"), v1);
        const QByteArray sha1 = QCryptographicHash::hash(v2, QCryptographicHash::Sha1).toHex();
        srv.routes[QStringLiteral("/App.AppImage.zsync")] = {
            200, "application/octet-stream",
            "zsync: 0.6.2\nFilename: App.AppImage\nLength: " + QByteArray::number(v2.size()) + "\nSHA-1: " + sha1 +
                "\n\nblocks"};
        // The server hands out something else of the same length.
        QByteArray tampered = v2;
        tampered[tampered.size() - 1] = 'X';
        srv.routes[QStringLiteral("/App.AppImage")] = {200, "application/octet-stream", tampered};

        AppImageUpdater up(mgr);
        QSignalSpy checked(&up, &AppImageUpdater::checked);
        up.check(app);
        QVERIFY(checked.wait(5000));
        const auto c = checked.first().at(1).value<UpdateCheck>();
        QVERIFY2(c.ok, qPrintable(c.error));
        QCOMPARE(c.size, qint64(v2.size()));
        QCOMPARE(c.sha1, QString::fromLatin1(sha1));

        QSignalSpy done(&up, &AppImageUpdater::updated);
        up.update(app, c);
        QVERIFY(done.wait(10000));
        const auto bad = done.first().at(1).value<OpResult>();
        QVERIFY(!bad.ok);
        QVERIFY(bad.message.contains(QStringLiteral("SHA-1")));
        QVERIFY(QFile::exists(app));
        QVERIFY(mgr.previousVersion(app).isEmpty());
        QVERIFY(QDir(paths.updateDir()).entryList(QDir::Files).isEmpty());

        // The real file goes through.
        srv.routes[QStringLiteral("/App.AppImage")] = {200, "application/octet-stream", v2};
        done.clear();
        up.update(app, c);
        QVERIFY(done.wait(10000));
        const auto good = done.first().at(1).value<OpResult>();
        QVERIFY2(good.ok, qPrintable(good.message));
    }

    void aShortDownloadIsNeverInstalled()
    {
        FakeServer srv;
        const QByteArray upd = "gh-releases-zsync|me|proj|latest|Proj-*.AppImage.zsync";
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/short"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("Proj-1.AppImage"), buildImage(upd, "v1"));
        const QByteArray v2 = buildImage(upd, "version two");
        srv.routes[QStringLiteral("/dl/Proj-2.AppImage")] = {200, "application/octet-stream", v2};
        AppImageUpdater up(mgr);
        UpdateCheck c;
        c.ok = c.available = true;
        c.latestName = QStringLiteral("Proj-2.AppImage");
        c.downloadUrl = srv.base() + QStringLiteral("/dl/Proj-2.AppImage");
        c.size = v2.size() + 100; // the release says it is bigger than what arrived
        QSignalSpy done(&up, &AppImageUpdater::updated);
        up.update(app, c);
        QVERIFY(done.wait(10000));
        const auto r = done.first().at(1).value<OpResult>();
        QVERIFY(!r.ok);
        QVERIFY(r.message.contains(QStringLiteral("incomplete")));
        QVERIFY(QFile::exists(app));
        QVERIFY(mgr.previousVersion(app).isEmpty());
    }

    void noUpdateInformationIsReportedPlainly()
    {
        AppImagePaths paths = AppImagePaths::sandbox(m_root.path() + QStringLiteral("/none"));
        AppImageManager mgr(paths);
        const QString app = install(paths.library, QStringLiteral("Plain.AppImage"), buildImage({}, "x"));
        AppImageUpdater up(mgr);
        QSignalSpy checked(&up, &AppImageUpdater::checked);
        up.check(app);
        QCOMPARE(checked.count(), 1);
        const auto c = checked.first().at(1).value<UpdateCheck>();
        QVERIFY(!c.ok);
        QVERIFY(!c.error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(AppImageUpdaterTest)
#include "tst_appimageupdater.moc"

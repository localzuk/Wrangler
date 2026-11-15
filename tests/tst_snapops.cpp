// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/snap/SnapOps.h"

#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtConcurrent>
#include <QtTest>

using namespace Wrangler;

namespace
{
// A stand-in for snapd on a unix socket: records every request and answers from a table.
class FakeSnapd : public QObject
{
  public:
    struct Request {
        QString method, path;
        QByteArray body;
        QByteArray headers;
    };
    QList<Request> requests;
    QLocalServer server;
    QHash<QString, QList<QPair<int, QByteArray>>> script; // "METHOD path" -> answers, the last one repeats
    QHash<QString, int> served;

    explicit FakeSnapd(const QString &path)
    {
        QLocalServer::removeServer(path);
        server.listen(path);
        connect(&server, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *s = server.nextPendingConnection()) {
                connect(s, &QLocalSocket::readyRead, s, [this, s] {
                    const QByteArray raw = s->readAll();
                    const qsizetype split = raw.indexOf("\r\n\r\n");
                    const QList<QByteArray> line = raw.left(raw.indexOf("\r\n")).split(' ');
                    Request r{QString::fromLatin1(line.value(0)), QString::fromLatin1(line.value(1)),
                              raw.mid(split + 4), raw.left(split)};
                    requests << r;
                    const QString key = r.method + QLatin1Char(' ') + r.path;
                    const auto answers = script.value(key);
                    QPair<int, QByteArray> a{404, "{\"type\":\"error\",\"result\":{\"message\":\"no route\"}}"};
                    if (!answers.isEmpty()) {
                        const int n = served[key]++;
                        a = answers.at(qMin<int>(n, int(answers.size()) - 1));
                    }
                    s->write("HTTP/1.1 " + QByteArray::number(a.first) +
                             " X\r\nContent-Type: application/json\r\nContent-Length: " +
                             QByteArray::number(a.second.size()) + "\r\nConnection: close\r\n\r\n" + a.second);
                    s->disconnectFromServer();
                });
            }
        });
    }
};

JobOutcome runInThread(const std::function<JobOutcome(Job &)> &work, Job &job)
{
    QFutureWatcher<JobOutcome> w;
    QSignalSpy done(&w, &QFutureWatcherBase::finished);
    w.setFuture(QtConcurrent::run([&] { return work(job); }));
    if (!done.wait(30000)) {
        return {false, QStringLiteral("timed out")};
    }
    return w.result();
}
} // namespace

class SnapOpsTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QString socket() const { return m_dir.path() + QStringLiteral("/snapd.socket"); }

  private Q_SLOTS:
    void listsOnlyDisabledRevisions()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("GET /v2/snaps?select=all")] = {
            {200, "{\"result\":[\n"
                  "            "
                  "{\"name\":\"firefox\",\"revision\":\"100\",\"version\":\"1\",\"status\":\"installed\",\"installed-"
                  "size\":1000},\n"
                  "            "
                  "{\"name\":\"firefox\",\"revision\":\"101\",\"version\":\"2\",\"status\":\"active\",\"installed-"
                  "size\":1100},\n"
                  "            "
                  "{\"name\":\"core22\",\"revision\":\"7\",\"version\":\"7\",\"status\":\"installed\",\"installed-"
                  "size\":50}]}"}};
        QList<SnapRevision> revs;
        QFutureWatcher<int> w;
        QSignalSpy done(&w, &QFutureWatcherBase::finished);
        w.setFuture(QtConcurrent::run([&] {
            revs = SnapOps::disabledRevisions(socket());
            return 0;
        }));
        QVERIFY(done.wait(10000));
        QCOMPARE(revs.size(), 2);
        QCOMPARE(revs.at(0).name, QStringLiteral("firefox"));
        QCOMPARE(revs.at(0).revision, QStringLiteral("100"));
        QCOMPARE(revs.at(0).size, qint64(1000));
        QVERIFY(!revs.at(0).active);
    }

    void removesASnapAndFollowsTheChange()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("POST /v2/snaps/spotify")] = {
            {202, "{\"type\":\"async\",\"status-code\":202,\"change\":\"42\"}"}};
        snapd.script[QStringLiteral("GET /v2/changes/42")] = {
            {200, "{\"result\":{\"id\":\"42\",\"ready\":false,\"status\":\"Doing\",\"tasks\":[{\"summary\":\"Remove "
                  "snap spotify\",\"status\":\"Doing\",\"progress\":{\"done\":1,\"total\":4}}]}}"},
            {200, "{\"result\":{\"id\":\"42\",\"ready\":true,\"status\":\"Done\",\"tasks\":[{\"summary\":\"Remove snap "
                  "spotify\",\"status\":\"Done\",\"progress\":{\"done\":4,\"total\":4}}]}}"}};

        Job job;
        QStringList lines;
        int lastPercent = -1;
        connect(&job, &Job::logLine, this, [&](const QString &l) { lines << l; });
        connect(&job, &Job::progress, this, [&](int p) { lastPercent = p; });

        const JobOutcome o = runInThread(
            [&](Job &j) { return SnapOps::remove(socket(), QStringLiteral("spotify"), {}, false, j); }, job);
        QVERIFY2(o.ok, qPrintable(o.summary));
        QTRY_COMPARE(lastPercent, 100);
        QVERIFY(!lines.filter(QStringLiteral("Remove snap spotify")).isEmpty());

        // The request asked polkit-capable interaction and carried a plain remove action.
        const FakeSnapd::Request post = snapd.requests.first();
        QCOMPARE(post.method, QStringLiteral("POST"));
        QVERIFY(post.headers.toLower().contains("x-allow-interaction: true"));
        const QJsonObject body = QJsonDocument::fromJson(post.body).object();
        QCOMPARE(body.value(QLatin1String("action")).toString(), QStringLiteral("remove"));
        QVERIFY(!body.contains(QLatin1String("revision")) && !body.contains(QLatin1String("purge")));
    }

    void removesOneOldRevision()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("POST /v2/snaps/firefox")] = {{202, "{\"change\":\"7\"}"}};
        snapd.script[QStringLiteral("GET /v2/changes/7")] = {
            {200, "{\"result\":{\"ready\":true,\"status\":\"Done\",\"tasks\":[]}}"}};
        Job job;
        QVERIFY(runInThread(
                    [&](Job &j) {
                        return SnapOps::remove(socket(), QStringLiteral("firefox"), QStringLiteral("100"), false, j);
                    },
                    job)
                    .ok);
        const QJsonObject body = QJsonDocument::fromJson(snapd.requests.first().body).object();
        QCOMPARE(body.value(QLatin1String("revision")).toString(), QStringLiteral("100"));
    }

    void reportsSnapdErrorsAndRefusals()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("POST /v2/snaps/busy")] = {{202, "{\"change\":\"9\"}"}};
        snapd.script[QStringLiteral("GET /v2/changes/9")] = {
            {200, "{\"result\":{\"ready\":true,\"status\":\"Error\",\"err\":\"cannot remove: snap is in "
                  "use\",\"tasks\":[]}}"}};
        snapd.script[QStringLiteral("POST /v2/snaps/nope")] = {
            {400, "{\"type\":\"error\",\"result\":{\"message\":\"snap \\\"nope\\\" is not installed\"}}"}};
        Job job;
        JobOutcome o =
            runInThread([&](Job &j) { return SnapOps::remove(socket(), QStringLiteral("busy"), {}, false, j); }, job);
        QVERIFY(!o.ok);
        QVERIFY2(o.summary.contains(QStringLiteral("in use")), qPrintable(o.summary));
        o = runInThread([&](Job &j) { return SnapOps::remove(socket(), QStringLiteral("nope"), {}, false, j); }, job);
        QVERIFY(!o.ok);
        QVERIFY2(o.summary.contains(QStringLiteral("not installed")), qPrintable(o.summary));
    }

    void rejectsBadNamesWithoutTalkingToSnapd()
    {
        FakeSnapd snapd(socket());
        Job job;
        for (const QString &bad : {QStringLiteral("../x"), QStringLiteral("a b"), QStringLiteral("Upper"),
                                   QStringLiteral("-x"), QString()}) {
            QVERIFY(!SnapOps::remove(socket(), bad, {}, false, job).ok);
        }
        QVERIFY(!SnapOps::remove(socket(), QStringLiteral("ok"), QStringLiteral("1; rm"), false, job).ok);
        QVERIFY(snapd.requests.isEmpty());
    }

    void unreachableSnapdIsACleanFailure()
    {
        Job job;
        const JobOutcome o =
            SnapOps::remove(m_dir.path() + QStringLiteral("/no-such-socket"), QStringLiteral("x"), {}, false, job);
        QVERIFY(!o.ok);
        QVERIFY(o.summary.contains(QStringLiteral("snapd")));
    }

    void planNamesTheSnapAndItsMissingBase()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("GET /v2/find?name=krita")] = {
            {200, "{\"result\":[{\"name\":\"krita\",\"title\":\"Krita\",\"version\":\"5.2\",\"base\":\"core22\","
                  "\"confinement\":\"strict\",\"download-size\":1000,\"channel\":\"stable\",\"publisher\":{\"display-"
                  "name\":\"Krita Foundation\"}}]}"}};
        snapd.script[QStringLiteral("GET /v2/find?name=core22")] = {
            {200,
             "{\"result\":[{\"name\":\"core22\",\"version\":\"22\",\"download-size\":300,\"channel\":\"stable\"}]}"}};
        snapd.script[QStringLiteral("GET /v2/snaps")] = {
            {200, "{\"result\":[{\"name\":\"core24\"},{\"name\":\"firefox\"}]}"}};
        SnapOps::SnapPlan plan;
        QFutureWatcher<int> w;
        QSignalSpy done(&w, &QFutureWatcherBase::finished);
        w.setFuture(QtConcurrent::run([&] {
            plan = SnapOps::planInstall(socket(), QStringLiteral("krita"));
            return 0;
        }));
        QVERIFY(done.wait(10000));
        QVERIFY2(plan.ok, qPrintable(plan.error));
        QCOMPARE(plan.parts.size(), 2);
        QCOMPARE(plan.parts.at(0).name, QStringLiteral("krita"));
        QCOMPARE(plan.parts.at(1).name, QStringLiteral("core22"));
        QCOMPARE(plan.parts.at(1).kind, QStringLiteral("base"));
        QCOMPARE(plan.downloadBytes, qint64(1300));
        QCOMPARE(plan.confinement, QStringLiteral("strict"));
        QCOMPARE(plan.publisher, QStringLiteral("Krita Foundation"));
        QVERIFY(plan.warnings.join(QLatin1Char(' ')).contains(QStringLiteral("content snaps")));
    }

    void planSkipsAnInstalledBaseAndWarnsAboutClassic()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("GET /v2/find?name=code")] = {
            {200, "{\"result\":[{\"name\":\"code\",\"base\":\"core20\",\"confinement\":\"classic\",\"download-size\":"
                  "500}]}"}};
        snapd.script[QStringLiteral("GET /v2/snaps")] = {{200, "{\"result\":[{\"name\":\"core20\"}]}"}};
        SnapOps::SnapPlan plan;
        QFutureWatcher<int> w;
        QSignalSpy done(&w, &QFutureWatcherBase::finished);
        w.setFuture(QtConcurrent::run([&] {
            plan = SnapOps::planInstall(socket(), QStringLiteral("code"));
            return 0;
        }));
        QVERIFY(done.wait(10000));
        QVERIFY(plan.ok);
        QCOMPARE(plan.parts.size(), 1); // core20 is already there
        QVERIFY(plan.warnings.join(QLatin1Char(' ')).contains(QStringLiteral("classic")));
        QCOMPARE(plan.confinement, QStringLiteral("classic"));
    }

    void planProblemsAreReported()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("GET /v2/find?name=have")] = {
            {200, "{\"result\":[{\"name\":\"have\",\"download-size\":1}]}"}};
        snapd.script[QStringLiteral("GET /v2/snaps")] = {{200, "{\"result\":[{\"name\":\"have\"}]}"}};
        SnapOps::SnapPlan installed, missing, bad;
        QFutureWatcher<int> w;
        QSignalSpy done(&w, &QFutureWatcherBase::finished);
        w.setFuture(QtConcurrent::run([&] {
            installed = SnapOps::planInstall(socket(), QStringLiteral("have"));
            missing = SnapOps::planInstall(socket(), QStringLiteral("nothing-here"));
            bad = SnapOps::planInstall(socket(), QStringLiteral("../etc"));
            return 0;
        }));
        QVERIFY(done.wait(10000));
        QVERIFY(!installed.ok && installed.error.contains(QStringLiteral("already installed")));
        QVERIFY(!missing.ok && missing.error.contains(QStringLiteral("store")));
        QVERIFY(!bad.ok);
    }

    void installsThroughSnapdWithChannelAndClassic()
    {
        FakeSnapd snapd(socket());
        snapd.script[QStringLiteral("POST /v2/snaps/code")] = {{202, "{\"change\":\"11\"}"}};
        snapd.script[QStringLiteral("GET /v2/changes/11")] = {
            {200, "{\"result\":{\"ready\":true,\"status\":\"Done\",\"tasks\":[]}}"}};
        Job job;
        const JobOutcome o = runInThread(
            [&](Job &j) {
                return SnapOps::install(socket(), QStringLiteral("code"), QStringLiteral("latest/stable"), true, j);
            },
            job);
        QVERIFY2(o.ok, qPrintable(o.summary));
        const FakeSnapd::Request post = snapd.requests.first();
        QVERIFY(post.headers.toLower().contains("x-allow-interaction: true"));
        const QJsonObject body = QJsonDocument::fromJson(post.body).object();
        QCOMPARE(body.value(QLatin1String("action")).toString(), QStringLiteral("install"));
        QCOMPARE(body.value(QLatin1String("channel")).toString(), QStringLiteral("latest/stable"));
        QVERIFY(body.value(QLatin1String("classic")).toBool());
        QVERIFY(!SnapOps::install(socket(), QStringLiteral("code"), QStringLiteral("bad channel;"), false, job).ok);
        QCOMPARE(SnapOps::installCommandLines(QStringLiteral("code"), QStringLiteral("latest/stable"), true),
                 QStringList{QStringLiteral("snap install --classic code")});
        QCOMPARE(SnapOps::installCommandLines(QStringLiteral("x"), QStringLiteral("latest/edge"), false),
                 QStringList{QStringLiteral("snap install --channel=latest/edge x")});
    }

    void dryRunCommandLines()
    {
        QCOMPARE(SnapOps::commandLines(QStringLiteral("a"), {}, false), QStringList{QStringLiteral("snap remove a")});
        QCOMPARE(SnapOps::commandLines(QStringLiteral("a"), QStringLiteral("5"), true),
                 QStringList{QStringLiteral("snap remove --purge --revision=5 a")});
    }
};

QTEST_GUILESS_MAIN(SnapOpsTest)
#include "tst_snapops.moc"

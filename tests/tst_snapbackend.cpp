// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/snap/SnapBackend.h"

#include <QJsonDocument>
#include <QtTest>

using namespace Wrangler;

class SnapBackendTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void parsesRecordedJson()
    {
        const auto snaps = QJsonDocument::fromJson(R"({"type":"sync","status-code":200,"result":[
            {"name":"firefox","title":"Firefox","version":"133.0","type":"app","base":"core22","confinement":"strict",
             "installed-size":280000000,"tracking-channel":"latest/stable","common-ids":["org.mozilla.firefox"],"apps":[{"name":"firefox"}]},
            {"name":"core22","type":"base","version":"1747","installed-size":75000000},
            {"name":"gnome-42-2204","type":"app","version":"176","installed-size":480000000},
            {"name":"pc-kernel","type":"kernel","version":"6.8"}]})");
        const auto conns = QJsonDocument::fromJson(R"({"result":{"established":[
            {"interface":"content","plug":{"snap":"firefox","plug":"gnome"},"slot":{"snap":"gnome-42-2204","slot":"c"}},
            {"interface":"network","plug":{"snap":"firefox","plug":"net"},"slot":{"snap":"snapd","slot":"net"}}]}})");
        const Inventory inv = SnapBackend::parse(snaps, conns);
        QCOMPARE(inv.items.size(), 4);

        const Item ff = inv.items.at(0);
        QCOMPARE(ff.name, QStringLiteral("Firefox"));
        QCOMPARE(ff.kind, Kind::Application);
        QVERIFY(ff.explicitlyInstalled);
        QCOMPARE(ff.appstreamId, QStringLiteral("org.mozilla.firefox"));
        QCOMPARE(ff.installedSize, qint64(280000000));

        QCOMPARE(inv.items.at(1).kind, Kind::Runtime); // base
        QCOMPARE(inv.items.at(2).kind, Kind::Runtime); // app without apps = content snap
        QVERIFY(!inv.items.at(2).explicitlyInstalled);
        QCOMPARE(inv.items.at(3).kind, Kind::KernelBoot);

        QCOMPARE(inv.edges.size(), 2); // base + content; the network connection is ignored
        QCOMPARE(inv.edges.at(0).type, EdgeType::SnapBase);
        QCOMPARE(inv.edges.at(1).type, EdgeType::SnapContent);
        QCOMPARE(inv.edges.at(1).to.id, QStringLiteral("gnome-42-2204"));
    }

    void decodesChunkedBodies()
    {
        QCOMPARE(SnapBackend::decodeChunked("5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n"), QByteArray("hello world"));
        // Nonsense sizes end the body instead of looping or reading past it.
        QCOMPARE(SnapBackend::decodeChunked("5\r\nhello\r\n-6\r\nxx\r\n"), QByteArray("hello"));
        QCOMPARE(SnapBackend::decodeChunked("ffffffff\r\nab\r\n"), QByteArray());
    }

    void missingSocketGivesEmptyInventory()
    {
        SnapBackend b(QStringLiteral("/nonexistent/snapd.socket"));
        QVERIFY(b.readInventory().items.isEmpty());
    }
};

QTEST_GUILESS_MAIN(SnapBackendTest)
#include "tst_snapbackend.moc"

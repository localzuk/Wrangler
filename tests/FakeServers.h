// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <QTcpSocket>

// Stand-ins for the network services Wrangler talks to, so install and update flows can be exercised end to end
// without touching the real ones.
namespace fakes
{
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
                    Reply r{404, "text/plain", "nope"};
                    if (routes.contains(path)) {
                        r = routes.value(path);
                    } else {
                        for (auto it = routes.cbegin(); it != routes.cend(); ++it) { // "/prefix*" routes
                            if (it.key().endsWith(QLatin1Char('*')) && path.startsWith(it.key().chopped(1))) {
                                r = it.value();
                                break;
                            }
                        }
                    }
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
} // namespace fakes

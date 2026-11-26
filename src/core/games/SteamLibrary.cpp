// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "games/SteamLibrary.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>

namespace Wrangler
{
namespace
{
constexpr quint32 Magic28 = 0x07564428; // keys written in place
constexpr quint32 Magic29 = 0x07564429; // keys are numbers into a table at the end of the file
// Per app, between its size and its data: state, last update, token, SHA-1, change number, data SHA-1.
constexpr qsizetype AppHeader = 4 + 4 + 8 + 20 + 4 + 20;

// A bounds-checked walk over Steam's binary key/value data. Any surprise ends the walk: `ok` turns false.
struct Reader {
    const char *p;
    const char *end;
    const QList<QByteArray> *keys; // format 29's table, or null
    bool ok = true;

    quint32 u32()
    {
        if (end - p < 4) {
            ok = false;
            return 0;
        }
        const quint32 v = qFromLittleEndian<quint32>(p);
        p += 4;
        return v;
    }
    QByteArray cstring()
    {
        const char *nul = static_cast<const char *>(memchr(p, 0, size_t(end - p)));
        if (!nul) {
            ok = false;
            return {};
        }
        const QByteArray s(p, nul - p);
        p = nul + 1;
        return s;
    }
    QByteArray key()
    {
        if (!keys) {
            return cstring();
        }
        const quint32 i = u32();
        if (i >= quint32(keys->size())) {
            ok = false;
            return {};
        }
        return keys->at(i);
    }
    void skip(qsizetype n)
    {
        if (end - p < n) {
            ok = false;
            return;
        }
        p += n;
    }
    // Reads one block; `path` is where we are, and only appinfo/common/* is kept.
    void block(const QByteArray &path, int depth, SteamAppInfo &out)
    {
        while (ok) {
            if (p >= end) {
                ok = false;
                return;
            }
            const quint8 type = quint8(*p++);
            if (type == 8) {
                return;
            }
            const QByteArray k = key().toLower();
            switch (type) {
            case 0:
                if (depth > 32) {
                    ok = false;
                    return;
                }
                block(depth < 2 ? path + '/' + k : path, depth + 1, out);
                break;
            case 1: {
                const QByteArray v = cstring();
                if (depth == 2 && path == "/appinfo/common") {
                    if (k == "name") {
                        out.name = QString::fromUtf8(v);
                    } else if (k == "type") {
                        out.type = QString::fromUtf8(v).toLower();
                    } else if (k == "icon") {
                        out.icon = QString::fromLatin1(v);
                    } else if (k == "oslist") {
                        out.oslist = QString::fromLatin1(v);
                    }
                }
                break;
            }
            case 2: // int
            case 3: // float
            case 4: // pointer
            case 6: // colour
                skip(4);
                break;
            case 7:  // uint64
            case 10: // int64
                skip(8);
                break;
            default:
                ok = false;
                return;
            }
        }
    }
};
// The snippet in one userdata/<user>/config/librarycache/<appid>.json: a list of [name, {data: …}] pairs.
QString cachedSnippet(const QString &root, const QString &appid)
{
    const QString users = root + QStringLiteral("/userdata");
    for (const QString &user : QDir(users).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile f(users + QLatin1Char('/') + user + QStringLiteral("/config/librarycache/") + appid +
                QStringLiteral(".json"));
        if (f.size() > 8 * 1024 * 1024 || !f.open(QIODevice::ReadOnly)) {
            continue;
        }
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
            const QJsonArray pair = v.toArray();
            if (pair.at(0).toString() != QLatin1String("descriptions")) {
                continue;
            }
            const QString text = pair.at(1)
                                     .toObject()
                                     .value(QStringLiteral("data"))
                                     .toObject()
                                     .value(QStringLiteral("strSnippet"))
                                     .toString();
            if (!text.isEmpty()) {
                return text;
            }
        }
    }
    return {};
}
} // namespace

QHash<QString, SteamAppInfo> parseSteamAppInfo(const QByteArray &data, const QSet<QString> &wanted)
{
    QHash<QString, SteamAppInfo> out;
    Reader file{data.constData(), data.constData() + data.size(), nullptr};
    const quint32 magic = file.u32();
    file.u32(); // universe
    if (!file.ok || (magic != Magic28 && magic != Magic29)) {
        return out;
    }
    QList<QByteArray> keys;
    if (magic == Magic29) {
        if (data.size() < 16) {
            return out;
        }
        const qint64 at = qFromLittleEndian<qint64>(data.constData() + 8);
        file.skip(8);
        if (at < 16 || at > data.size() - 4) {
            return out;
        }
        Reader table{data.constData() + at, data.constData() + data.size(), nullptr};
        const quint32 n = table.u32();
        for (quint32 i = 0; i < n && table.ok; ++i) {
            keys.append(table.cstring());
        }
        if (!table.ok) {
            return out;
        }
    }
    while (file.ok) {
        const quint32 appid = file.u32();
        if (appid == 0) {
            break;
        }
        const quint32 size = file.u32();
        const char *start = file.p;
        file.skip(size);
        const QString id = QString::number(appid);
        if (!file.ok || size <= AppHeader || !wanted.contains(id)) {
            continue;
        }
        Reader app{start + AppHeader, start + size, magic == Magic29 ? &keys : nullptr};
        SteamAppInfo info;
        app.block({}, 0, info);
        if (!info.name.isEmpty()) {
            out.insert(id, info);
        }
    }
    return out;
}

QList<SteamGame> steamLibrary(const GamePaths &paths)
{
    QList<SteamGame> out;
    QSet<QString> seen;
    static const QRegularExpression digits(QStringLiteral("^[0-9]{1,10}$"));
    static const QRegularExpression hash(QStringLiteral("^[0-9a-f]{40}$"));
    for (const SteamRoot &root : steamRoots(paths)) {
        const QString cache = root.dir + QStringLiteral("/appcache/librarycache");
        QSet<QString> wanted;
        for (const QString &d : QDir(cache).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (digits.match(d).hasMatch() && !seen.contains(d)) {
                wanted.insert(d);
            }
        }
        QFile f(root.dir + QStringLiteral("/appcache/appinfo.vdf"));
        if (wanted.isEmpty() || f.size() > 512 * 1024 * 1024 || !f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QHash<QString, SteamAppInfo> apps = parseSteamAppInfo(f.readAll(), wanted);
        for (auto it = apps.cbegin(); it != apps.cend(); ++it) {
            if (it->type != QLatin1String("game")) {
                continue;
            }
            SteamGame g;
            g.appid = it.key();
            g.name = it->name;
            g.oslist = it->oslist;
            g.description = cachedSnippet(root.dir, g.appid);
            g.flatpak = root.flatpak;
            g.snap = root.snap;
            const QString named =
                cache + QLatin1Char('/') + g.appid + QLatin1Char('/') + it->icon + QStringLiteral(".jpg");
            g.icon = hash.match(it->icon).hasMatch() && QFile::exists(named) ? named : steamIcon(root.dir, g.appid);
            seen.insert(g.appid);
            out.append(g);
        }
    }
    return out;
}
} // namespace Wrangler

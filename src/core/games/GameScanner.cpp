// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "games/GameScanner.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

namespace Wrangler
{
// ---------------------------------------------------------------- KeyValues

const VdfNode *VdfNode::child(const QString &key) const
{
    for (const auto &k : kids) {
        if (k.first.compare(key, Qt::CaseInsensitive) == 0) {
            return &k.second;
        }
    }
    return nullptr;
}

QString VdfNode::text(const QString &key) const
{
    const VdfNode *c = child(key);
    return c ? c->value : QString();
}

namespace
{
struct VdfReader {
    const QString s;
    int i = 0;

    void skip()
    {
        while (i < s.size()) {
            if (s[i].isSpace()) {
                ++i;
            } else if (s.mid(i, 2) == QLatin1String("//")) {
                while (i < s.size() && s[i] != QLatin1Char('\n')) {
                    ++i;
                }
            } else {
                break;
            }
        }
    }
    // A quoted string, a brace, or "" at the end.
    QString token(bool *isString)
    {
        skip();
        *isString = false;
        if (i >= s.size()) {
            return {};
        }
        if (s[i] == QLatin1Char('{') || s[i] == QLatin1Char('}')) {
            return QString(s[i++]);
        }
        if (s[i] == QLatin1Char('"')) {
            ++i;
            QString out;
            while (i < s.size() && s[i] != QLatin1Char('"')) {
                if (s[i] == QLatin1Char('\\') && i + 1 < s.size()) {
                    ++i;
                    out += s[i] == QLatin1Char('n') ? QLatin1Char('\n') : s[i];
                } else {
                    out += s[i];
                }
                ++i;
            }
            ++i;
            *isString = true;
            return out;
        }
        QString out; // an unquoted word
        while (i < s.size() && !s[i].isSpace() && s[i] != QLatin1Char('{') && s[i] != QLatin1Char('}')) {
            out += s[i++];
        }
        *isString = true;
        return out;
    }
    VdfNode object(int depth)
    {
        VdfNode node;
        while (depth < 40) {
            bool str = false;
            const QString key = token(&str);
            if (!str) {
                break; // "}" or the end
            }
            skip();
            if (i < s.size() && s[i] == QLatin1Char('{')) {
                ++i;
                VdfNode c = object(depth + 1);
                node.kids.append({key, c});
            } else {
                bool vstr = false;
                VdfNode c;
                c.value = token(&vstr);
                node.kids.append({key, c});
            }
        }
        return node;
    }
};
} // namespace

VdfNode parseVdf(const QByteArray &data)
{
    VdfReader r{QString::fromUtf8(data)};
    return r.object(0);
}

// ---------------------------------------------------------------- helpers

qint64 parseHumanSize(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([0-9.]+)\\s*([KMGT]?)i?B?\\s*$"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(text);
    if (!m.hasMatch()) {
        return -1;
    }
    bool ok = false;
    const double v = m.captured(1).toDouble(&ok);
    if (!ok) {
        return -1;
    }
    const QString unit = m.captured(2).toUpper();
    const double mult = unit == QLatin1String("K")   ? 1024.0
                        : unit == QLatin1String("M") ? 1024.0 * 1024
                        : unit == QLatin1String("G") ? 1024.0 * 1024 * 1024
                        : unit == QLatin1String("T") ? 1024.0 * 1024 * 1024 * 1024
                                                     : 1.0;
    return qint64(v * mult);
}

qint64 directorySize(const QString &path)
{
    if (path.isEmpty() || !QFileInfo(path).isDir()) {
        return -1;
    }
    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

void measureSizes(QList<GameEntry> &entries)
{
    for (GameEntry &e : entries) {
        if (e.size < 0 && !e.path.isEmpty()) {
            e.size = directorySize(e.path);
        }
    }
}

GamePaths GamePaths::system()
{
    return {QDir::homePath()};
}

namespace
{
QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QList<QString> subdirs(const QString &dir)
{
    QList<QString> out;
    const QFileInfoList l = QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &fi : l) {
        out << fi.absoluteFilePath();
    }
    return out;
}

// The first of `names` that exists in `dir`, as a path; empty when none does.
QString firstExisting(const QString &dir, const QStringList &names)
{
    for (const QString &n : names) {
        if (QFileInfo(dir + QLatin1Char('/') + n).isFile()) {
            return dir + QLatin1Char('/') + n;
        }
    }
    return {};
}

// ---------------------------------------------------------------- Steam

// Steam keeps a small icon (named by its hash) and bigger art for each game in its library cache.
QString steamIcon(const QString &root, const QString &appid)
{
    const QString dir = root + QStringLiteral("/appcache/librarycache/") + appid;
    static const QRegularExpression hashed(QStringLiteral("^[0-9a-f]{40}\\.(jpg|png)$"));
    const QStringList files = QDir(dir).entryList(QDir::Files, QDir::Name);
    for (const QString &f : files) {
        if (hashed.match(f).hasMatch()) {
            return dir + QLatin1Char('/') + f;
        }
    }
    return firstExisting(
        dir, {QStringLiteral("library_600x900.jpg"), QStringLiteral("logo.png"), QStringLiteral("header.jpg")});
}

bool isSteamRuntimeName(const QString &name)
{
    static const QRegularExpression re(
        QStringLiteral("^(Proton( |$)|Steam Linux Runtime|Steamworks Common Redistributables|Steam Runtime)"));
    return re.match(name).hasMatch();
}

void scanSteam(const GamePaths &p, QList<GameEntry> &out)
{
    struct Root {
        QString dir;
        bool flatpak;
    };
    const QList<Root> roots{{p.home + QStringLiteral("/.local/share/Steam"), false},
                            {p.home + QStringLiteral("/.steam/steam"), false},
                            {p.home + QStringLiteral("/.var/app/com.valvesoftware.Steam/.local/share/Steam"), true}};
    QSet<QString> seenLibraries, seenRoots;
    for (const Root &r : roots) {
        const QString canon = QFileInfo(r.dir).canonicalFilePath();
        if (canon.isEmpty() || seenRoots.contains(canon)) {
            continue;
        }
        seenRoots.insert(canon);
        QStringList libraries{canon};
        const VdfNode lf = parseVdf(readFile(canon + QStringLiteral("/steamapps/libraryfolders.vdf")));
        if (const VdfNode *folders = lf.child(QStringLiteral("libraryfolders"))) {
            for (const auto &k : folders->kids) {
                const QString path = k.second.text(QStringLiteral("path"));
                if (!path.isEmpty()) {
                    libraries << path;
                }
            }
        }
        for (const QString &lib : std::as_const(libraries)) {
            const QString libCanon = QFileInfo(lib).canonicalFilePath();
            if (libCanon.isEmpty() || seenLibraries.contains(libCanon)) {
                continue;
            }
            seenLibraries.insert(libCanon);
            const QString apps = libCanon + QStringLiteral("/steamapps");
            const QFileInfoList manifests =
                QDir(apps).entryInfoList({QStringLiteral("appmanifest_*.acf")}, QDir::Files, QDir::Name);
            for (const QFileInfo &mf : manifests) {
                const VdfNode root = parseVdf(readFile(mf.absoluteFilePath()));
                const VdfNode *st = root.child(QStringLiteral("AppState"));
                if (!st) {
                    continue;
                }
                const QString name = st->text(QStringLiteral("name"));
                const QString id = st->text(QStringLiteral("appid"));
                const int flags = st->text(QStringLiteral("StateFlags")).toInt();
                if (name.isEmpty() || id.isEmpty() || !(flags & 4)) { // 4: fully installed
                    continue;
                }
                GameEntry e;
                e.launcher = QStringLiteral("steam");
                e.id = id;
                e.title = name;
                e.flatpak = r.flatpak;
                e.icon = steamIcon(canon, id);
                e.runtime = isSteamRuntimeName(name);
                e.detail = e.runtime ? QObject::tr("Steam runtime or compatibility tool") : QString();
                const QString dir = st->text(QStringLiteral("installdir"));
                if (!dir.isEmpty()) {
                    e.path = apps + QStringLiteral("/common/") + dir;
                }
                bool ok = false;
                const qint64 size = st->text(QStringLiteral("SizeOnDisk")).toLongLong(&ok);
                e.size = ok ? size : -1;
                out.append(e);
            }
        }
        // Proton builds the user added by hand (GE-Proton and friends).
        for (const QString &d : subdirs(canon + QStringLiteral("/compatibilitytools.d"))) {
            GameEntry e;
            e.launcher = QStringLiteral("steam");
            e.id = QStringLiteral("tool:") + QFileInfo(d).fileName();
            e.title = QFileInfo(d).fileName();
            e.detail = QObject::tr("Custom Proton build");
            e.path = d;
            e.runtime = true;
            e.flatpak = r.flatpak;
            out.append(e);
        }
    }
}

// ---------------------------------------------------------------- Lutris

void scanLutris(const GamePaths &p, QList<GameEntry> &out)
{
    const QList<QPair<QString, bool>> roots{{p.home + QStringLiteral("/.local/share/lutris"), false},
                                            {p.home + QStringLiteral("/.var/app/net.lutris.Lutris/data/lutris"), true}};
    QSet<QString> seen;
    for (const auto &r : roots) {
        const QString canon = QFileInfo(r.first).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon)) {
            continue;
        }
        seen.insert(canon);
        const QString dbFile = canon + QStringLiteral("/pga.db");
        if (QFileInfo::exists(dbFile)) {
            const QString conn = QStringLiteral("wrangler-lutris-") + QUuid::createUuid().toString(QUuid::Id128);
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(dbFile);
                db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
                if (db.open()) {
                    QSqlQuery q(db);
                    // Games Lutris runs through Steam are Steam's games, listed once there.
                    if (q.exec(QStringLiteral(
                            "SELECT id, name, runner, directory, slug FROM games WHERE installed = 1 AND "
                            "IFNULL(runner, '') != 'steam' AND IFNULL(service, '') != 'steam'"))) {
                        while (q.next()) {
                            GameEntry e;
                            e.launcher = QStringLiteral("lutris");
                            e.id = q.value(0).toString();
                            e.title = q.value(1).toString();
                            e.detail = q.value(2).toString();
                            e.path = q.value(3).toString();
                            e.flatpak = r.second;
                            const QString slug = q.value(4).toString();
                            if (!slug.isEmpty()) {
                                // The desktop icon Lutris extracted, else its cover art.
                                for (const QString &iconDir :
                                     {p.home + QStringLiteral("/.local/share/icons/hicolor/128x128/apps"),
                                      p.home + QStringLiteral("/.local/share/icons/hicolor/64x64/apps")}) {
                                    e.icon = firstExisting(iconDir,
                                                           {QStringLiteral("lutris_") + slug + QStringLiteral(".png")});
                                    if (!e.icon.isEmpty()) {
                                        break;
                                    }
                                }
                                if (e.icon.isEmpty()) {
                                    e.icon =
                                        firstExisting(canon + QStringLiteral("/coverart"),
                                                      {slug + QStringLiteral(".jpg"), slug + QStringLiteral(".png")});
                                }
                            }
                            if (!e.title.isEmpty()) {
                                out.append(e);
                            }
                        }
                    }
                }
            }
            QSqlDatabase::removeDatabase(conn);
        }
        // Wine and other runners Lutris downloaded, and its support runtimes.
        for (const QString &runner : subdirs(canon + QStringLiteral("/runners"))) {
            const QString runnerName = QFileInfo(runner).fileName();
            // Wine keeps one folder per build; an emulator keeps its whole installation in its own folder.
            const bool versioned = runnerName == QLatin1String("wine") || runnerName == QLatin1String("proton");
            const QStringList items = versioned ? subdirs(runner) : QStringList{runner};
            for (const QString &item : items) {
                GameEntry e;
                e.launcher = QStringLiteral("lutris");
                e.id = QStringLiteral("runner:") + runnerName +
                       (versioned ? QLatin1Char('/') + QFileInfo(item).fileName() : QString());
                e.title = versioned ? QFileInfo(item).fileName() : runnerName;
                e.detail = versioned ? QObject::tr("%1 runner").arg(runnerName) : QObject::tr("Emulator or runner");
                e.path = item;
                e.runtime = true;
                e.flatpak = r.second;
                out.append(e);
            }
        }
        for (const QString &rt : subdirs(canon + QStringLiteral("/runtime"))) {
            GameEntry e;
            e.launcher = QStringLiteral("lutris");
            e.id = QStringLiteral("runtime:") + QFileInfo(rt).fileName();
            e.title = QFileInfo(rt).fileName();
            e.detail = QObject::tr("Lutris runtime component");
            e.path = rt;
            e.runtime = true;
            e.flatpak = r.second;
            out.append(e);
        }
    }
}

// ---------------------------------------------------------------- Heroic

// Every object in a Heroic library file that names a game: Epic, GOG and Amazon files differ in shape.
void collectTitles(const QJsonValue &v, QHash<QString, QString> &titles, int depth = 0)
{
    if (depth > 6) {
        return;
    }
    if (v.isArray()) {
        for (const QJsonValue &c : v.toArray()) {
            collectTitles(c, titles, depth + 1);
        }
    } else if (v.isObject()) {
        const QJsonObject o = v.toObject();
        const QString title = o.value(QStringLiteral("title")).toString();
        for (const char *key : {"app_name", "appName", "id"}) {
            const QString id = o.value(QLatin1String(key)).toString();
            if (!id.isEmpty() && !title.isEmpty()) {
                titles.insert(id, title);
            }
        }
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (it.value().isArray() || it.value().isObject()) {
                collectTitles(it.value(), titles, depth + 1);
            }
        }
    }
}

void scanHeroic(const GamePaths &p, QList<GameEntry> &out)
{
    const QList<QPair<QString, bool>> roots{
        {p.home + QStringLiteral("/.config/heroic"), false},
        {p.home + QStringLiteral("/.var/app/com.heroicgameslauncher.hgl/config/heroic"), true}};
    QSet<QString> seen;
    for (const auto &r : roots) {
        const QString canon = QFileInfo(r.first).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon)) {
            continue;
        }
        seen.insert(canon);
        QHash<QString, QString> titles;
        for (const QString &lib : {QStringLiteral("legendary_library.json"), QStringLiteral("gog_library.json"),
                                   QStringLiteral("nile_library.json"), QStringLiteral("zoom_library.json")}) {
            collectTitles(QJsonDocument::fromJson(readFile(canon + QStringLiteral("/store_cache/") + lib)).object(),
                          titles);
            collectTitles(QJsonDocument::fromJson(readFile(canon + QStringLiteral("/store_cache/") + lib)).array(),
                          titles);
        }
        auto add = [&](const QString &store, const QString &id, const QString &title, const QString &path,
                       qint64 size) {
            GameEntry e;
            e.launcher = QStringLiteral("heroic");
            e.id = id;
            e.title = !title.isEmpty()      ? title
                      : titles.contains(id) ? titles.value(id)
                      : !path.isEmpty()     ? QFileInfo(path).fileName()
                                            : id;
            e.detail = store;
            e.path = path;
            e.size = size;
            e.flatpak = r.second;
            e.icon =
                firstExisting(canon + QStringLiteral("/icons"),
                              {id + QStringLiteral(".png"), id + QStringLiteral(".jpg"), id + QStringLiteral(".webp")});
            out.append(e);
        };
        auto sizeOf = [](const QJsonValue &v) -> qint64 {
            if (v.isDouble()) {
                return qint64(v.toDouble());
            }
            return v.isString() ? parseHumanSize(v.toString()) : -1;
        };

        // Epic (legendary): an object keyed by app name.
        const QJsonObject epic =
            QJsonDocument::fromJson(readFile(canon + QStringLiteral("/legendaryConfig/legendary/installed.json")))
                .object();
        for (auto it = epic.begin(); it != epic.end(); ++it) {
            const QJsonObject o = it.value().toObject();
            if (o.value(QStringLiteral("is_dlc")).toBool()) {
                continue;
            }
            add(QObject::tr("Epic Games"), it.key(), o.value(QStringLiteral("title")).toString(),
                o.value(QStringLiteral("install_path")).toString(), sizeOf(o.value(QStringLiteral("install_size"))));
        }
        // GOG and Zoom: {"installed": [...]}.
        for (const QString &store : {QStringLiteral("gog_store"), QStringLiteral("zoom_store")}) {
            const QJsonArray arr =
                QJsonDocument::fromJson(readFile(canon + QLatin1Char('/') + store + QStringLiteral("/installed.json")))
                    .object()
                    .value(QStringLiteral("installed"))
                    .toArray();
            for (const QJsonValue &v : arr) {
                const QJsonObject o = v.toObject();
                if (o.value(QStringLiteral("is_dlc")).toBool()) {
                    continue;
                }
                add(store == QLatin1String("gog_store") ? QStringLiteral("GOG") : QStringLiteral("Zoom"),
                    o.value(QStringLiteral("appName")).toString(), o.value(QStringLiteral("title")).toString(),
                    o.value(QStringLiteral("install_path")).toString(),
                    sizeOf(o.value(QStringLiteral("install_size"))));
            }
        }
        // Amazon (nile): an array.
        const QJsonArray amazon =
            QJsonDocument::fromJson(readFile(canon + QStringLiteral("/nile_config/nile/installed.json"))).array();
        for (const QJsonValue &v : amazon) {
            const QJsonObject o = v.toObject();
            add(QObject::tr("Amazon Games"), o.value(QStringLiteral("id")).toString(),
                o.value(QStringLiteral("title")).toString(), o.value(QStringLiteral("path")).toString(),
                sizeOf(o.value(QStringLiteral("size"))));
        }
        // Games and apps added by hand.
        const QJsonArray side = QJsonDocument::fromJson(readFile(canon + QStringLiteral("/sideload_apps/library.json")))
                                    .object()
                                    .value(QStringLiteral("games"))
                                    .toArray();
        for (const QJsonValue &v : side) {
            const QJsonObject o = v.toObject();
            if (!o.value(QStringLiteral("is_installed")).toBool()) {
                continue;
            }
            add(QObject::tr("Added by hand"), o.value(QStringLiteral("app_name")).toString(),
                o.value(QStringLiteral("title")).toString(), o.value(QStringLiteral("folder_name")).toString(), -1);
        }
        // Wine, Proton and DXVK builds Heroic downloaded.
        for (const QString &kind : subdirs(canon + QStringLiteral("/tools"))) {
            for (const QString &tool : subdirs(kind)) {
                GameEntry e;
                e.launcher = QStringLiteral("heroic");
                e.id = QStringLiteral("tool:") + QFileInfo(kind).fileName() + QLatin1Char('/') +
                       QFileInfo(tool).fileName();
                e.title = QFileInfo(tool).fileName();
                e.detail = QObject::tr("%1 build").arg(QFileInfo(kind).fileName());
                e.path = tool;
                e.runtime = true;
                e.flatpak = r.second;
                out.append(e);
            }
        }
    }
}
} // namespace

QList<GameEntry> scanGames(const GamePaths &paths)
{
    QList<GameEntry> out;
    scanSteam(paths, out);
    scanLutris(paths, out);
    scanHeroic(paths, out);
    return out;
}
} // namespace Wrangler

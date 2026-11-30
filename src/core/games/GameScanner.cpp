// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "games/GameScanner.h"

#include "categorise/Yaml.h"
#include "games/SteamLibrary.h"

#include <QDateTime>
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
#include <QSqlRecord>
#include <QStandardPaths>
#include <QUuid>

#include <functional>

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
            e.measured = e.size >= 0;
        }
    }
    // A launcher that installs games into its own folder (a store inside a Wine prefix) would otherwise be charged for
    // all of them, and so would they. What lives inside another entry is counted once, in its own entry.
    for (GameEntry &outer : entries) {
        if (!outer.measured || outer.path.isEmpty()) {
            continue;
        }
        const QString prefix = QDir::cleanPath(outer.path) + QLatin1Char('/');
        qint64 inner = 0;
        for (const GameEntry &other : std::as_const(entries)) {
            if (&other == &outer || other.path.isEmpty() || other.size <= 0) {
                continue;
            }
            const QString otherPath = QDir::cleanPath(other.path) + QLatin1Char('/');
            if (otherPath != prefix && otherPath.startsWith(prefix)) {
                inner += other.size;
                ++outer.inside;
            }
        }
        outer.size = qMax<qint64>(0, outer.size - inner);
    }
}

GamePaths GamePaths::system()
{
    GamePaths p;
    p.home = QDir::homePath();
    // The standard folders honour XDG_DATA_HOME and XDG_CONFIG_HOME when the user has moved them.
    p.dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    p.configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return p;
}

QString classifyLauncherFolder(const QString &path)
{
    const QDir d(path);
    if (path.isEmpty() || !d.exists()) {
        return {};
    }
    if (d.exists(QStringLiteral("steamapps")) || d.exists(QStringLiteral("libraryfolders.vdf")) ||
        !d.entryList({QStringLiteral("appmanifest_*.acf")}, QDir::Files).isEmpty()) {
        return QStringLiteral("steam");
    }
    if (d.exists(QStringLiteral("pga.db"))) {
        return QStringLiteral("lutris");
    }
    for (const char *marker : {"legendaryConfig", "gog_store", "nile_config", "sideload_apps", "store_cache"}) {
        if (d.exists(QLatin1String(marker))) {
            return QStringLiteral("heroic");
        }
    }
    // CurseForge: the folder holding "minecraft" (its Instances, Install and Backups), or that "minecraft" folder.
    if (QDir(path + QStringLiteral("/minecraft/Instances")).exists() ||
        (QDir(path + QStringLiteral("/Instances")).exists() &&
         (d.exists(QStringLiteral("Install")) || d.exists(QStringLiteral("Backups")) ||
          !QDir(path + QStringLiteral("/Instances"))
               .entryList({QStringLiteral("*")}, QDir::Dirs | QDir::NoDotAndDotDot)
               .isEmpty()))) {
        return QStringLiteral("curseforge");
    }
    // Prism Launcher: the data folder, with its instances and instance groups.
    if (d.exists(QStringLiteral("instances")) &&
        (d.exists(QStringLiteral("prismlauncher.cfg")) ||
         QFileInfo::exists(path + QStringLiteral("/instances/instgroups.json")))) {
        return QStringLiteral("prism");
    }
    // Bottles: its data folder (with a "bottles" folder of bottles), or that "bottles" folder itself.
    for (const QString &base : QStringList{path, path + QStringLiteral("/bottles")}) {
        for (const QString &k : QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (QFileInfo::exists(base + QLatin1Char('/') + k + QStringLiteral("/bottle.yml"))) {
                return QStringLiteral("bottles");
            }
        }
    }
    // itch: its settings folder, with the database of what it installed.
    if (QFileInfo::exists(path + QStringLiteral("/db/butler.db")) ||
        QFileInfo::exists(path + QStringLiteral("/butler.db"))) {
        return QStringLiteral("itch");
    }
    return {};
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

bool isSteamRuntimeName(const QString &name)
{
    static const QRegularExpression re(
        QStringLiteral("^(Proton( |$)|Steam Linux Runtime|Steamworks Common Redistributables|Steam Runtime)"));
    return re.match(name).hasMatch();
}

void scanSteam(const GamePaths &p, QList<GameEntry> &out)
{
    QSet<QString> seenLibraries;
    for (const SteamRoot &r : steamRoots(p)) {
        const QString canon = r.dir;
        QList<int> rootGames; // the games this copy of Steam has installed, by index in `out`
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
                e.snap = r.snap;
                e.icon = steamIcon(canon, id);
                e.runtime = isSteamRuntimeName(name);
                if (!e.runtime) {
                    e.steamAppId = id;
                    e.steamAppIdFrom = QStringLiteral("steam");
                    rootGames.append(int(out.size()));
                }
                e.detail = e.runtime ? QObject::tr("Steam runtime or compatibility tool") : QString();
                // StateFlags bit 2: an update is required. Steam writes this when it has seen a newer build, so it is
                // only as fresh as the last time Steam was running.
                if (flags & 2) {
                    const qint64 todo = st->text(QStringLiteral("BytesToDownload")).toLongLong();
                    const qint64 done = st->text(QStringLiteral("BytesDownloaded")).toLongLong();
                    e.updateBytes = qMax<qint64>(0, todo - done);
                }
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
        // Native or through Proton: what Steam says the game runs on, unless the user forced a compatibility tool.
        if (!rootGames.isEmpty()) {
            const QHash<QString, QString> forced =
                steamCompatToolMapping(readFile(canon + QStringLiteral("/config/config.vdf")));
            QSet<QString> wanted;
            for (int i : std::as_const(rootGames)) {
                wanted.insert(out.at(i).id);
            }
            QFile info(canon + QStringLiteral("/appcache/appinfo.vdf"));
            const QHash<QString, SteamAppInfo> apps = info.size() <= 512 * 1024 * 1024 && info.open(QIODevice::ReadOnly)
                                                          ? parseSteamAppInfo(info.readAll(), wanted)
                                                          : QHash<QString, SteamAppInfo>();
            for (int i : std::as_const(rootGames)) {
                GameEntry &g = out[i];
                g.platform = steamPlatform(apps.value(g.id).oslist, forced.contains(g.id));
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
            e.snap = r.snap;
            out.append(e);
        }
    }
}

// ---------------------------------------------------------------- Lutris

QString normalised(const QString &name)
{
    QString out;
    for (const QChar ch : name.toLower()) {
        if (ch.isLetterOrNumber()) {
            out += ch;
        }
    }
    return out;
}

// Stores that run inside a Wine prefix keep the games they install in the prefix, in a known place. Those games are
// what takes the space; the store itself is small.
struct StoreLayout {
    const char *store;
    const char *folder; // relative to the prefix
};
const StoreLayout kStoreLayouts[] = {
    {"Ubisoft Connect", "drive_c/Program Files (x86)/Ubisoft/Ubisoft Game Launcher/games"},
    {"Epic Games Store", "drive_c/Program Files/Epic Games"},
    {"EA App", "drive_c/Program Files/EA Games"},
    {"GOG Galaxy", "drive_c/Program Files (x86)/GOG Galaxy/Games"},
    {"Steam (in Wine)", "drive_c/Program Files (x86)/Steam/steamapps/common"},
};

void mergeLutrisGames(QList<GameEntry> games, QList<GameEntry> &out)
{
    // The same game registered in the native Lutris and in the Flatpak one is one install: same name, same folder.
    QList<GameEntry> unique;
    QHash<QString, int> byKey;
    for (const GameEntry &g : std::as_const(games)) {
        const QString where = g.path.isEmpty() ? QString() : QDir::cleanPath(g.path);
        const QString key = normalised(g.title) + QLatin1Char('|') + where;
        const auto it = byKey.constFind(key);
        if (it != byKey.constEnd()) {
            GameEntry &first = unique[*it];
            first.detail += QObject::tr(" · registered in both Lutris and Lutris (Flatpak)");
            if (first.icon.isEmpty()) {
                first.icon = g.icon;
            }
            continue;
        }
        byKey.insert(key, int(unique.size()));
        unique.append(g);
    }

    // One copy has a folder and the other none (a second Lutris that never recorded it): they are the same entry.
    for (int i = int(unique.size()) - 1; i >= 0; --i) {
        if (!unique.at(i).path.isEmpty() || unique.at(i).runtime) {
            continue;
        }
        for (int j = 0; j < unique.size(); ++j) {
            if (j != i && !unique.at(j).path.isEmpty() && unique.at(j).detail.startsWith(unique.at(i).detail) &&
                normalised(unique.at(j).title) == normalised(unique.at(i).title)) {
                unique.removeAt(i);
                break;
            }
        }
    }

    // Games a store installed inside its own Wine prefix: list each one with its own size.
    QSet<QString> prefixesDone;
    const int registered = int(unique.size());
    for (int i = 0; i < registered; ++i) {
        const GameEntry store = unique.at(i);
        if (store.path.isEmpty() || store.runtime) {
            continue;
        }
        const QString prefix = QFileInfo(store.path).canonicalFilePath();
        if (prefix.isEmpty() || prefixesDone.contains(prefix)) {
            continue;
        }
        prefixesDone.insert(prefix);
        for (const StoreLayout &layout : kStoreLayouts) {
            const QString root = prefix + QLatin1Char('/') + QLatin1String(layout.folder);
            for (const QString &gameDir : subdirs(root)) {
                const QString name = QFileInfo(gameDir).fileName();
                if (name == QLatin1String("Launcher") || name.startsWith(QLatin1String("DirectXRedist")) ||
                    name == QLatin1String("Epic Online Services")) {
                    continue;
                }
                // Lutris often has a shortcut of its own for the game, with no folder recorded: give it this one.
                bool claimed = false;
                for (int j = 0; j < unique.size() && !claimed; ++j) {
                    GameEntry &other = unique[j];
                    if (j != i && other.path.isEmpty() && !other.runtime &&
                        normalised(other.title) == normalised(name)) {
                        other.path = gameDir;
                        other.detail =
                            QObject::tr("%1, installed by %2").arg(other.detail, QLatin1String(layout.store));
                        claimed = true;
                    }
                }
                if (!claimed) {
                    GameEntry g;
                    g.launcher = QStringLiteral("lutris");
                    g.id = QStringLiteral("inner:") + QString::number(i) + QLatin1Char('/') + name;
                    g.title = name;
                    g.detail = QObject::tr("Installed by %1 (in Lutris)").arg(QLatin1String(layout.store));
                    g.platform = QStringLiteral("windows"); // a Windows store's game in a Wine prefix
                    g.path = gameDir;
                    g.flatpak = store.flatpak;
                    g.icon = store.icon; // the store's own picture is the closest thing it has
                    unique.append(g);
                }
            }
        }
    }
    out += unique;
}

void scanLutris(const GamePaths &p, QList<GameEntry> &out)
{
    QList<QPair<QString, bool>> roots{{p.data() + QStringLiteral("/lutris"), false},
                                      {p.home + QStringLiteral("/.var/app/net.lutris.Lutris/data/lutris"), true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("lutris")) {
            roots.append({extra, false});
        }
    }
    QSet<QString> seen;
    QList<GameEntry> games; // from every Lutris install, before the same game seen twice is merged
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
                    if (q.exec(QStringLiteral("SELECT * FROM games WHERE installed = 1 AND "
                                              "IFNULL(runner, '') != 'steam' AND IFNULL(service, '') != 'steam'"))) {
                        // By name: older Lutris databases lack some columns (platform).
                        const QSqlRecord rec = q.record();
                        const int cId = rec.indexOf(QStringLiteral("id")), cName = rec.indexOf(QStringLiteral("name")),
                                  cRunner = rec.indexOf(QStringLiteral("runner")),
                                  cDir = rec.indexOf(QStringLiteral("directory")),
                                  cSlug = rec.indexOf(QStringLiteral("slug")),
                                  cPlatform = rec.indexOf(QStringLiteral("platform"));
                        auto col = [&q](int c) { return c < 0 ? QString() : q.value(c).toString(); };
                        while (q.next()) {
                            GameEntry e;
                            e.launcher = QStringLiteral("lutris");
                            e.id = col(cId);
                            e.title = col(cName);
                            e.detail = col(cRunner);
                            e.path = col(cDir);
                            e.flatpak = r.second;
                            // The runner says how it runs: "linux" is a native build, Wine and Proton run Windows ones.
                            const QString runner = e.detail.toLower();
                            const QString platform = col(cPlatform).toLower();
                            if (runner == QLatin1String("linux") || platform == QLatin1String("linux")) {
                                e.platform = QStringLiteral("linux");
                            } else if (runner == QLatin1String("wine") || runner == QLatin1String("proton") ||
                                       platform == QLatin1String("windows")) {
                                e.platform = QStringLiteral("windows");
                            }
                            const QString slug = col(cSlug);
                            if (!slug.isEmpty()) {
                                // The desktop icon Lutris extracted, else its cover art.
                                for (const QString &iconDir :
                                     QStringList{p.data() + QStringLiteral("/icons/hicolor/128x128/apps"),
                                                 p.data() + QStringLiteral("/icons/hicolor/64x64/apps")}) {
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
                                games.append(e);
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
    mergeLutrisGames(games, out);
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
    QList<QPair<QString, bool>> roots{
        {p.config() + QStringLiteral("/heroic"), false},
        {p.home + QStringLiteral("/.var/app/com.heroicgameslauncher.hgl/config/heroic"), true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("heroic")) {
            roots.append({extra, false});
        }
    }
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
        // Heroic keeps what it learnt from the umu database: "<runner>_<app name>" -> "umu-<Steam app id>".
        const QJsonObject umu =
            QJsonDocument::fromJson(readFile(canon + QStringLiteral("/store_cache/umu.json"))).object();
        auto add = [&](const QString &store, const QString &id, const QString &title, const QString &path, qint64 size,
                       const QString &runner, const QString &platform) {
            GameEntry e;
            e.launcher = QStringLiteral("heroic");
            e.id = id;
            e.platform = platform.toLower() == QLatin1String("linux")     ? QStringLiteral("linux")
                         : platform.toLower() == QLatin1String("windows") ? QStringLiteral("windows")
                                                                          : QString();
            e.steamAppId = steamAppIdFromUmu(umu.value(runner + QLatin1Char('_') + id).toString());
            if (!e.steamAppId.isEmpty()) {
                e.steamAppIdFrom = QStringLiteral("umu");
            }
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
                o.value(QStringLiteral("install_path")).toString(), sizeOf(o.value(QStringLiteral("install_size"))),
                QStringLiteral("legendary"), o.value(QStringLiteral("platform")).toString());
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
                    o.value(QStringLiteral("install_path")).toString(), sizeOf(o.value(QStringLiteral("install_size"))),
                    store == QLatin1String("gog_store") ? QStringLiteral("gog") : QStringLiteral("zoom"),
                    o.value(QStringLiteral("platform")).toString());
            }
        }
        // Amazon (nile): an array.
        const QJsonArray amazon =
            QJsonDocument::fromJson(readFile(canon + QStringLiteral("/nile_config/nile/installed.json"))).array();
        for (const QJsonValue &v : amazon) {
            const QJsonObject o = v.toObject();
            add(QObject::tr("Amazon Games"), o.value(QStringLiteral("id")).toString(),
                o.value(QStringLiteral("title")).toString(), o.value(QStringLiteral("path")).toString(),
                sizeOf(o.value(QStringLiteral("size"))), QStringLiteral("nile"),
                QStringLiteral("windows")); // Amazon only sells Windows builds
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
                o.value(QStringLiteral("title")).toString(), o.value(QStringLiteral("folder_name")).toString(), -1,
                QStringLiteral("sideload"), o.value(QStringLiteral("platform")).toString());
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

// ---------------------------------------------------------------- CurseForge, Prism, Bottles, itch

QString loaderName(const QString &raw)
{
    // "neoforge-21.1.248" -> "NeoForge 21.1.248"; "fabric-0.19.5-1.21.1" -> "Fabric 0.19.5"
    const int dash = raw.indexOf(QLatin1Char('-'));
    const QString kind = (dash < 0 ? raw : raw.left(dash)).toLower();
    QString version = dash < 0 ? QString() : raw.mid(dash + 1);
    QString name = kind == QLatin1String("neoforge") ? QStringLiteral("NeoForge")
                   : kind == QLatin1String("forge")  ? QStringLiteral("Forge")
                   : kind == QLatin1String("fabric") ? QStringLiteral("Fabric")
                   : kind == QLatin1String("quilt")  ? QStringLiteral("Quilt")
                                                     : kind;
    if (kind == QLatin1String("fabric") || kind == QLatin1String("quilt")) {
        version = version.section(QLatin1Char('-'), 0, 0); // the rest is the Minecraft version
    }
    return version.isEmpty() ? name : name + QLatin1Char(' ') + version;
}

QString join(const QStringList &parts)
{
    QStringList kept;
    for (const QString &p : parts) {
        if (!p.isEmpty()) {
            kept << p;
        }
    }
    return kept.join(QStringLiteral(" · "));
}

// Where CurseForge keeps Minecraft: the folder its own settings name, then the usual places, then folders the user
// added.
QStringList curseforgeRoots(const GamePaths &p)
{
    QStringList roots;
    const QJsonObject storage =
        QJsonDocument::fromJson(readFile(p.config() + QStringLiteral("/CurseForge/storage.json"))).object();
    // "minecraft-settings" is a JSON document stored as a string.
    const QJsonObject mc =
        QJsonDocument::fromJson(storage.value(QStringLiteral("minecraft-settings")).toString().toUtf8()).object();
    if (const QString configured = mc.value(QStringLiteral("minecraftRoot")).toString(); !configured.isEmpty()) {
        roots << configured;
    }
    for (const char *guess : {"/Documents/curseforge/minecraft", "/Documents/CurseForge/minecraft",
                              "/curseforge/minecraft", "/CurseForge/minecraft"}) {
        roots << p.home + QLatin1String(guess);
    }
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("curseforge")) {
            roots << (QDir(extra + QStringLiteral("/Instances")).exists() ? extra
                                                                          : extra + QStringLiteral("/minecraft"));
        }
    }
    return roots;
}

void scanCurseForge(const GamePaths &p, QList<GameEntry> &out)
{
    QSet<QString> seen;
    for (const QString &root : curseforgeRoots(p)) {
        const QString canon = QFileInfo(root).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon) || !QDir(canon + QStringLiteral("/Instances")).exists()) {
            continue;
        }
        seen.insert(canon);
        for (const QString &dir : subdirs(canon + QStringLiteral("/Instances"))) {
            const QString folder = QFileInfo(dir).fileName();
            const QJsonObject o =
                QJsonDocument::fromJson(readFile(dir + QStringLiteral("/minecraftinstance.json"))).object();
            GameEntry e;
            e.launcher = QStringLiteral("curseforge");
            e.id = folder;
            e.title = o.value(QStringLiteral("name")).toString();
            if (e.title.isEmpty()) {
                e.title = folder;
            }
            const QString game = o.value(QStringLiteral("gameVersion")).toString();
            const QString loader =
                o.value(QStringLiteral("baseModLoader")).toObject().value(QStringLiteral("name")).toString();
            QString pack =
                o.value(QStringLiteral("installedModpack")).toObject().value(QStringLiteral("name")).toString();
            if (pack.isEmpty()) {
                pack = o.value(QStringLiteral("manifest")).toObject().value(QStringLiteral("name")).toString();
            }
            const int mods = int(o.value(QStringLiteral("installedAddons")).toArray().size());
            e.detail = join(
                {game.isEmpty() ? QString() : QObject::tr("Minecraft %1").arg(game),
                 loader.isEmpty() ? (o.value(QStringLiteral("isVanilla")).toBool() ? QObject::tr("Vanilla") : QString())
                                  : loaderName(loader),
                 pack == e.title ? QString() : pack, mods > 0 ? QObject::tr("%n mod(s)", nullptr, mods) : QString()});
            e.path = dir;
            out.append(e);
        }
        for (const QString &dir : subdirs(canon + QStringLiteral("/Backups"))) {
            GameEntry e;
            e.launcher = QStringLiteral("curseforge");
            e.id = QStringLiteral("backup:") + QFileInfo(dir).fileName();
            // "Astro Engineers Expert_1774730802": the number is when it was made.
            static const QRegularExpression stamp(QStringLiteral("^(.*)_(\\d{9,11})$"));
            const auto m = stamp.match(QFileInfo(dir).fileName());
            e.title = m.hasMatch() ? m.captured(1) : QFileInfo(dir).fileName();
            e.detail =
                m.hasMatch()
                    ? QObject::tr("Backup made %1")
                          .arg(QDateTime::fromSecsSinceEpoch(m.captured(2).toLongLong()).date().toString(Qt::ISODate))
                    : QObject::tr("Backup of an instance");
            e.path = dir;
            e.runtime = true;
            out.append(e);
        }
        if (QDir(canon + QStringLiteral("/Install")).exists()) {
            GameEntry e;
            e.launcher = QStringLiteral("curseforge");
            e.id = QStringLiteral("install");
            e.title = QObject::tr("Minecraft files");
            e.detail = QObject::tr("Runtime and libraries shared by every instance");
            e.path = canon + QStringLiteral("/Install");
            e.runtime = true;
            out.append(e);
        }
    }
    // The app's own settings, login data and web cache.
    const QString appData = p.config() + QStringLiteral("/CurseForge");
    if (!seen.isEmpty() && QDir(appData).exists()) {
        GameEntry e;
        e.launcher = QStringLiteral("curseforge");
        e.id = QStringLiteral("appdata");
        e.title = QObject::tr("CurseForge app data");
        e.detail = QObject::tr("Settings, sign-in and cache of the app itself");
        e.path = appData;
        e.runtime = true;
        out.append(e);
    }
}

void scanPrism(const GamePaths &p, QList<GameEntry> &out)
{
    QList<QPair<QString, bool>> roots{
        {p.data() + QStringLiteral("/PrismLauncher"), false},
        {p.home + QStringLiteral("/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher"), true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("prism")) {
            roots.append({extra, false});
        }
    }
    QSet<QString> seen;
    for (const auto &r : roots) {
        const QString canon = QFileInfo(r.first).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon)) {
            continue;
        }
        seen.insert(canon);
        for (const QString &dir : subdirs(canon + QStringLiteral("/instances"))) {
            const QString folder = QFileInfo(dir).fileName();
            if (folder.startsWith(QLatin1Char('_')) || folder.startsWith(QLatin1Char('.'))) {
                continue; // the launcher's own scratch folders
            }
            // instance.cfg is a flat key=value file.
            QHash<QString, QString> cfg;
            for (const QByteArray &line : readFile(dir + QStringLiteral("/instance.cfg")).split('\n')) {
                const int eq = line.indexOf('=');
                if (eq > 0) {
                    cfg.insert(QString::fromUtf8(line.left(eq)).trimmed(),
                               QString::fromUtf8(line.mid(eq + 1)).trimmed());
                }
            }
            if (cfg.isEmpty() && !QFileInfo::exists(dir + QStringLiteral("/mmc-pack.json"))) {
                continue; // not an instance
            }
            QString game, loader;
            for (const QJsonValue &c : QJsonDocument::fromJson(readFile(dir + QStringLiteral("/mmc-pack.json")))
                                           .object()
                                           .value(QStringLiteral("components"))
                                           .toArray()) {
                const QJsonObject o = c.toObject();
                const QString uid = o.value(QStringLiteral("uid")).toString();
                const QString version = o.value(QStringLiteral("version")).toString();
                if (uid == QLatin1String("net.minecraft")) {
                    game = version;
                } else if (uid == QLatin1String("net.neoforged")) {
                    loader = QStringLiteral("NeoForge ") + version;
                } else if (uid == QLatin1String("net.minecraftforge")) {
                    loader = QStringLiteral("Forge ") + version;
                } else if (uid == QLatin1String("net.fabricmc.fabric-loader")) {
                    loader = QStringLiteral("Fabric ") + version;
                } else if (uid == QLatin1String("org.quiltmc.quilt-loader")) {
                    loader = QStringLiteral("Quilt ") + version;
                }
            }
            GameEntry e;
            e.launcher = QStringLiteral("prism");
            e.id = folder;
            e.title = cfg.value(QStringLiteral("name"), folder);
            e.detail = join({game.isEmpty() ? QString() : QObject::tr("Minecraft %1").arg(game), loader});
            e.path = dir;
            e.flatpak = r.second;
            out.append(e);
        }
        // What every instance shares.
        for (const char *shared : {"libraries", "assets", "java", "meta"}) {
            const QString dir = canon + QLatin1Char('/') + QLatin1String(shared);
            if (!QDir(dir).exists()) {
                continue;
            }
            GameEntry e;
            e.launcher = QStringLiteral("prism");
            e.id = QStringLiteral("shared:") + QLatin1String(shared);
            e.title = QLatin1String(shared) == QLatin1String("java")     ? QObject::tr("Java runtimes")
                      : QLatin1String(shared) == QLatin1String("assets") ? QObject::tr("Minecraft assets")
                      : QLatin1String(shared) == QLatin1String("meta")   ? QObject::tr("Version data")
                                                                         : QObject::tr("Minecraft libraries");
            e.detail = QObject::tr("Shared by every instance");
            e.path = dir;
            e.runtime = true;
            e.flatpak = r.second;
            out.append(e);
        }
    }
}

void scanBottles(const GamePaths &p, QList<GameEntry> &out)
{
    QList<QPair<QString, bool>> roots{{p.data() + QStringLiteral("/bottles"), false},
                                      {p.home + QStringLiteral("/.var/app/com.usebottles.bottles/data/bottles"), true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("bottles")) {
            // The data folder holds "bottles"; if the user chose that folder itself, its parent is the data folder.
            roots.append(
                {QDir(extra + QStringLiteral("/bottles")).exists() ? extra : QFileInfo(extra).absolutePath(), false});
        }
    }
    QSet<QString> seen;
    for (const auto &r : roots) {
        const QString canon = QFileInfo(r.first).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon)) {
            continue;
        }
        seen.insert(canon);
        for (const QString &dir : subdirs(canon + QStringLiteral("/bottles"))) {
            const QJsonObject y = parseYaml(readFile(dir + QStringLiteral("/bottle.yml"))).toObject();
            if (y.isEmpty()) {
                continue;
            }
            const QString folder = QFileInfo(dir).fileName();
            GameEntry e;
            e.launcher = QStringLiteral("bottles");
            e.id = folder;
            e.title = y.value(QStringLiteral("Name")).toString(folder);
            const QString runner = y.value(QStringLiteral("Runner")).toString();
            const QString env = y.value(QStringLiteral("Environment")).toString();
            const int programs = int(y.value(QStringLiteral("External_Programs")).toObject().size());
            e.detail = join({QObject::tr("Wine prefix"), env, runner,
                             programs > 0 ? QObject::tr("%n program(s)", nullptr, programs) : QString()});
            e.platform = QStringLiteral("windows"); // everything in a bottle runs through Wine
            // A bottle kept somewhere else says where.
            const QString custom = y.value(QStringLiteral("Custom_Path")).toString() == QLatin1String("true")
                                       ? y.value(QStringLiteral("Path")).toString()
                                       : QString();
            e.path = !custom.isEmpty() && QDir(custom).exists() ? custom : dir;
            e.flatpak = r.second;
            out.append(e);
        }
        // Wine builds and translation layers Bottles downloaded.
        const QString top = canon;
        for (const char *kind : {"runners", "dxvk", "vkd3d", "nvapi", "latencyflex", "runtimes", "sdk"}) {
            for (const QString &item : subdirs(top + QLatin1Char('/') + QLatin1String(kind))) {
                GameEntry e;
                e.launcher = QStringLiteral("bottles");
                e.id = QStringLiteral("tool:") + QLatin1String(kind) + QLatin1Char('/') + QFileInfo(item).fileName();
                e.title = QFileInfo(item).fileName();
                e.detail = QLatin1String(kind) == QLatin1String("runners")
                               ? QObject::tr("Wine runner")
                               : QObject::tr("%1 build").arg(QString::fromLatin1(kind));
                e.path = item;
                e.runtime = true;
                e.flatpak = r.second;
                out.append(e);
            }
        }
    }
}

// itch keeps what it installed ("caves") in a SQLite database. Column names are looked up rather than assumed, so a
// change in itch's schema loses the details, not the games: its install folders are listed anyway.
void scanItch(const GamePaths &p, QList<GameEntry> &out)
{
    QList<QPair<QString, bool>> roots{{p.config() + QStringLiteral("/itch"), false},
                                      {p.home + QStringLiteral("/.var/app/io.itch.itch/config/itch"), true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("itch")) {
            roots.append({extra, false});
        }
    }
    QSet<QString> seen;
    for (const auto &r : roots) {
        const QString canon = QFileInfo(r.first).canonicalFilePath();
        if (canon.isEmpty() || seen.contains(canon)) {
            continue;
        }
        seen.insert(canon);
        QSet<QString> listed; // folders already described by the database
        const QString dbFile = QFileInfo::exists(canon + QStringLiteral("/db/butler.db"))
                                   ? canon + QStringLiteral("/db/butler.db")
                                   : canon + QStringLiteral("/butler.db");
        if (QFileInfo::exists(dbFile)) {
            const QString conn = QStringLiteral("wrangler-itch-") + QUuid::createUuid().toString(QUuid::Id128);
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(dbFile);
                db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
                if (db.open()) {
                    auto columns = [&db](const QString &table) {
                        QSet<QString> cols;
                        QSqlQuery q(db);
                        if (q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) {
                            while (q.next()) {
                                cols.insert(q.value(1).toString());
                            }
                        }
                        return cols;
                    };
                    const QSet<QString> caves = columns(QStringLiteral("caves")),
                                        games = columns(QStringLiteral("games")),
                                        places = columns(QStringLiteral("install_locations"));
                    auto col = [](const QSet<QString> &have, const char *name, const char *otherwise = "''") {
                        return have.contains(QLatin1String(name)) ? QLatin1String(name) : QLatin1String(otherwise);
                    };
                    if (!caves.isEmpty()) {
                        const bool canJoinGames = games.contains(QStringLiteral("id")) &&
                                                  games.contains(QStringLiteral("title")) &&
                                                  caves.contains(QStringLiteral("game_id"));
                        const bool canJoinPlaces = places.contains(QStringLiteral("id")) &&
                                                   places.contains(QStringLiteral("path")) &&
                                                   caves.contains(QStringLiteral("install_location_id"));
                        const QString sql =
                            QStringLiteral("SELECT c.id, %1, %2, %3, %4, %5 FROM caves c %6 %7")
                                .arg(canJoinGames ? QStringLiteral("g.title") : QStringLiteral("''"),
                                     QStringLiteral("c.") + col(caves, "installed_size", "0"),
                                     QStringLiteral("c.") + col(caves, "install_folder_name"),
                                     QStringLiteral("c.") + col(caves, "custom_install_folder"),
                                     canJoinPlaces ? QStringLiteral("l.path") : QStringLiteral("''"),
                                     canJoinGames ? QStringLiteral("LEFT JOIN games g ON g.id = c.game_id") : QString(),
                                     canJoinPlaces
                                         ? QStringLiteral(
                                               "LEFT JOIN install_locations l ON l.id = c.install_location_id")
                                         : QString());
                        QSqlQuery q(db);
                        if (q.exec(sql)) {
                            while (q.next()) {
                                const QString custom = q.value(4).toString();
                                const QString place = q.value(5).toString();
                                const QString folderName = q.value(3).toString();
                                const QString path = !custom.isEmpty() ? custom
                                                     : (!place.isEmpty() && !folderName.isEmpty())
                                                         ? place + QLatin1Char('/') + folderName
                                                         : QString();
                                GameEntry e;
                                e.launcher = QStringLiteral("itch");
                                e.id = q.value(0).toString();
                                e.title = !q.value(1).toString().isEmpty() ? q.value(1).toString()
                                          : !folderName.isEmpty()          ? folderName
                                                                           : e.id;
                                e.detail = QStringLiteral("itch.io");
                                e.path = path;
                                e.size = q.value(2).toLongLong() > 0 ? q.value(2).toLongLong() : -1;
                                e.flatpak = r.second;
                                if (!path.isEmpty()) {
                                    listed.insert(QDir::cleanPath(path));
                                }
                                out.append(e);
                            }
                        }
                    }
                }
            }
            QSqlDatabase::removeDatabase(conn);
        }
        // Whatever sits in itch's own install folder that the database did not name.
        for (const QString &dir : subdirs(canon + QStringLiteral("/apps"))) {
            if (listed.contains(QDir::cleanPath(dir)) || QFileInfo(dir).fileName().startsWith(QLatin1Char('.'))) {
                continue;
            }
            GameEntry e;
            e.launcher = QStringLiteral("itch");
            e.id = QStringLiteral("folder:") + QFileInfo(dir).fileName();
            e.title = QFileInfo(dir).fileName();
            e.detail = QStringLiteral("itch.io");
            e.path = dir;
            e.flatpak = r.second;
            out.append(e);
        }
    }
}

} // namespace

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

QList<SteamRoot> steamRoots(const GamePaths &p)
{
    QList<SteamRoot> roots{
        {p.data() + QStringLiteral("/Steam"), false, false},
        {p.home + QStringLiteral("/.steam/steam"), false, false},
        {p.home + QStringLiteral("/.steam/root"), false, false},
        {p.home + QStringLiteral("/.var/app/com.valvesoftware.Steam/.local/share/Steam"), true, false},
        {p.home + QStringLiteral("/snap/steam/common/.local/share/Steam"), false, true}};
    for (const QString &extra : p.extraFolders) {
        if (classifyLauncherFolder(extra) == QLatin1String("steam")) {
            // A steamapps folder itself (not its parent) was chosen: its parent is the library.
            roots.append(
                {QFileInfo(extra).fileName() == QLatin1String("steamapps") ? QFileInfo(extra).absolutePath() : extra,
                 false, false});
        }
    }
    QList<SteamRoot> out;
    QSet<QString> seen;
    for (SteamRoot r : std::as_const(roots)) {
        r.dir = QFileInfo(r.dir).canonicalFilePath();
        if (!r.dir.isEmpty() && !seen.contains(r.dir)) {
            seen.insert(r.dir);
            out.append(r);
        }
    }
    return out;
}

QList<GameEntry> scanSteamGames(const GamePaths &paths)
{
    QList<GameEntry> out;
    scanSteam(paths, out);
    return out;
}

QList<GameEntry> scanGames(const GamePaths &paths)
{
    QList<GameEntry> out;
    scanSteam(paths, out);
    scanLutris(paths, out);
    scanHeroic(paths, out);
    scanCurseForge(paths, out);
    scanPrism(paths, out);
    scanBottles(paths, out);
    scanItch(paths, out);
    // Games from other launchers that are also on Steam, by name, against what this Steam has listed here.
    QList<QPair<QString, QString>> steamGames;
    for (const SteamGame &g : steamLibrary(paths)) {
        steamGames.append({g.appid, g.name});
    }
    for (const GameEntry &e : std::as_const(out)) {
        if (e.steamAppIdFrom == QLatin1String("steam")) {
            steamGames.append({e.steamAppId, e.title});
        }
    }
    matchSteamAppIds(out, steamGames);
    return out;
}

QHash<QString, QString> steamCompatToolMapping(const QByteArray &configVdf)
{
    QHash<QString, QString> out;
    // InstallConfigStore/Software/Valve/Steam/CompatToolMapping, though only the last part matters.
    std::function<void(const VdfNode &)> walk = [&](const VdfNode &n) {
        for (const auto &k : n.kids) {
            if (k.first.compare(QLatin1String("CompatToolMapping"), Qt::CaseInsensitive) == 0) {
                for (const auto &app : k.second.kids) {
                    const QString tool = app.second.text(QStringLiteral("name"));
                    bool numeric = false;
                    app.first.toUInt(&numeric);
                    if (numeric && app.first != QLatin1String("0") && !tool.isEmpty()) {
                        out.insert(app.first, tool);
                    }
                }
            } else {
                walk(k.second);
            }
        }
    };
    walk(parseVdf(configVdf));
    return out;
}

QString steamPlatform(const QString &oslist, bool compatToolForced)
{
    if (compatToolForced) {
        return QStringLiteral("windows");
    }
    if (oslist.trimmed().isEmpty()) {
        return {};
    }
    return oslist.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(QStringLiteral("linux"))
               ? QStringLiteral("linux")
               : QStringLiteral("windows");
}

QString steamAppIdFromUmu(const QString &umuId)
{
    static const QRegularExpression re(QStringLiteral("^umu-([0-9]{1,10})$"));
    const QRegularExpressionMatch m = re.match(umuId);
    return m.hasMatch() && m.captured(1) != QLatin1String("0") ? m.captured(1) : QString();
}

void matchSteamAppIds(QList<GameEntry> &entries, const QList<QPair<QString, QString>> &steamGames)
{
    QHash<QString, QSet<QString>> byName; // normalised name -> the app ids carrying it
    for (const auto &g : steamGames) {
        const QString n = normalised(g.second);
        if (n.size() >= 3) {
            byName[n].insert(g.first);
        }
    }
    for (GameEntry &e : entries) {
        if (e.runtime || !e.steamAppId.isEmpty() || e.platform == QLatin1String("linux")) {
            continue;
        }
        const QSet<QString> ids = byName.value(normalised(e.title));
        if (ids.size() == 1) {
            e.steamAppId = *ids.cbegin();
            e.steamAppIdFrom = QStringLiteral("name");
        }
    }
}
} // namespace Wrangler

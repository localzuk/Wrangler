// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogIndex.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>

#include "catalog/AppDetails.h"

#include <AppStreamQt/bundle.h>
#include <AppStreamQt/component.h>
#include <AppStreamQt/developer.h>
#include <AppStreamQt/icon.h>
#include <AppStreamQt/launchable.h>
#include <AppStreamQt/pool.h>
#include <AppStreamQt/release-list.h>
#include <AppStreamQt/release.h>
#include <alpm.h>

namespace Wrangler
{
namespace
{
// A private, uniquely named connection for the lifetime of one call; sqlite handles are cheap to open.
struct Db {
    QString name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool ok = false;
    explicit Db(const QString &path, bool readOnly = true)
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        // Only worker threads open the index, so waiting out another thread's write (ratings arriving, a snap answer
        // being cached) is better than failing after SQLite's default five seconds and reporting no index.
        db.setConnectOptions(readOnly ? QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=30000")
                                      : QStringLiteral("QSQLITE_BUSY_TIMEOUT=30000"));
        ok = db.open();
    }
    ~Db()
    {
        {
            QSqlDatabase db = QSqlDatabase::database(name, false);
            if (db.isOpen()) {
                db.close();
            }
        }
        QSqlDatabase::removeDatabase(name);
    }
    QSqlDatabase get() const { return QSqlDatabase::database(name); }
};

QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

CatalogEntry fromRow(QSqlQuery &q)
{
    CatalogEntry e;
    e.ref = {static_cast<Source>(q.value(1).toInt()), q.value(2).toString()};
    e.name = q.value(3).toString();
    e.summary = q.value(4).toString();
    e.appstreamId = q.value(5).toString();
    e.launchable = q.value(6).toString();
    e.version = q.value(7).toString();
    e.installedSize = q.value(8).toLongLong();
    e.downloadSize = q.value(9).toLongLong();
    e.origin = q.value(10).toString();
    e.categories = q.value(11).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts);
    e.keywords = q.value(12).toString();
    e.icon = q.value(13).toString();
    e.publisher = q.value(14).toString();
    e.confinement = q.value(15).toString();
    e.hasAppData = q.value(16).toInt() != 0;
    e.base = q.value(17).toString();
    e.url = q.value(18).toString();
    e.details = q.value(19).toString();
    e.license = q.value(20).toString();
    e.rating = q.value(21).toDouble();
    e.ratingCount = q.value(22).toInt();
    e.released = q.value(23).toLongLong();
    e.homepage = q.value(24).toString();
    return e;
}

// 2: licence, rating; 3: Steam games; 4: their descriptions; 5: Flatpak sizes; 6: release dates; 7: app details
// (long description, screenshots, links)
// 8: Flatpak entries carry their version; 9: pacman packages their URL; 10: every entry its homepage
constexpr int SchemaVersion = 10;

constexpr auto Columns = "id, source, ref, name, summary, appstream_id, launchable, version, isize, dsize, origin, "
                         "categories, keywords, icon, publisher, confinement, has_appdata, base, url, details, "
                         "license, rating, rating_count, released, homepage";

QString cleanId(QString id)
{
    if (id.endsWith(QLatin1String(".desktop"))) {
        id.chop(8);
    }
    return id;
}

void applyRatingsTo(QList<CatalogEntry> &entries, const QHash<QString, Rating> &ratings)
{
    if (ratings.isEmpty()) {
        return;
    }
    for (CatalogEntry &e : entries) {
        const auto it = ratings.constFind(ratingKey(e.appstreamId));
        if (it != ratings.constEnd()) {
            e.rating = it->average;
            e.ratingCount = it->count;
        }
    }
}

bool insertEntry(QSqlQuery &q, const CatalogEntry &e)
{
    q.addBindValue(int(e.ref.source));
    q.addBindValue(e.ref.id);
    q.addBindValue(e.name);
    q.addBindValue(e.summary);
    q.addBindValue(cleanId(e.appstreamId));
    q.addBindValue(e.launchable);
    q.addBindValue(e.version);
    q.addBindValue(e.installedSize);
    q.addBindValue(e.downloadSize);
    q.addBindValue(e.origin);
    q.addBindValue(e.categories.join(QLatin1Char(';')));
    q.addBindValue(e.keywords);
    q.addBindValue(e.icon);
    q.addBindValue(e.publisher);
    q.addBindValue(e.confinement);
    q.addBindValue(e.hasAppData ? 1 : 0);
    q.addBindValue(e.base);
    q.addBindValue(e.url);
    q.addBindValue(e.details);
    q.addBindValue(e.license);
    q.addBindValue(e.rating);
    q.addBindValue(e.ratingCount);
    q.addBindValue(e.released);
    q.addBindValue(e.homepage);
    q.addBindValue(CatalogIndex::normalise(e.name));
    return q.exec();
}

struct AppMeta {
    QString name, summary, id, launchable, icon, publisher, keywords, license, homepage;
    QStringList categories;
    qint64 released = 0;
    QString version; // of the newest release AppStream lists
    bool desktop = false;
};

QStringList repoList(const CatalogIndex::BuildOptions &o)
{
    if (!o.repos.isEmpty()) {
        return o.repos;
    }
    QProcess p;
    p.start(QStringLiteral("pacman-conf"), {QStringLiteral("--repo-list")});
    if (!p.waitForFinished(10000)) {
        return {};
    }
    return QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

// Everything AppStream knows: metadata for pacman packages, and Flatpak apps as their own entries. `details` gets
// each app's long description, screenshots and links, once from the distribution's data and once from Flathub's.
void collectAppStream(QHash<QString, AppMeta> &byPackage, QList<CatalogEntry> &flatpaks, QList<AppDetails> &details)
{
    QSet<QString> haveDetails; // "id|flatpak": an app can be in several catalogues of one kind; the first one wins
    AppStream::Pool pool;
    pool.setFlags(AppStream::Pool::Flags(AppStream::Pool::FlagLoadOsCatalog) | AppStream::Pool::FlagLoadFlatpak);
    if (!pool.load()) {
        return;
    }
    const auto components = pool.components();
    for (const AppStream::Component &c : components) {
        const auto kind = c.kind();
        const bool desktop = kind == AppStream::Component::KindDesktopApp;
        if (!desktop && kind != AppStream::Component::KindConsoleApp) {
            continue;
        }
        AppMeta m;
        m.name = c.name();
        m.summary = c.summary();
        m.id = cleanId(c.id());
        const QStringList launch = c.launchable(AppStream::Launchable::KindDesktopId).entries();
        m.launchable = launch.isEmpty() ? QString() : launch.first();
        m.categories = c.categories();
        m.keywords = c.keywords().join(QLatin1Char(' '));
        m.publisher = c.developer().name();
        m.license = c.projectLicense();
        m.homepage = c.url(AppStream::Component::UrlKindHomepage).toString();
        m.desktop = desktop;
        const auto releases = c.releasesPlain(); // what the catalogue carries; nothing is fetched
        for (const AppStream::Release &release : releases.entries()) {
            if (release.timestamp().isValid() && release.timestamp().toSecsSinceEpoch() >= m.released) {
                m.released = release.timestamp().toSecsSinceEpoch();
                if (!release.version().isEmpty()) {
                    m.version = release.version();
                }
            }
        }
        // An image on disk (Flathub ships cached ones, named after the app id, which no icon theme has) beats a
        // theme name; apps without cached images fall back to their theme name.
        int bestWidth = -1;
        QString cachedIcon, stockIcon;
        for (const AppStream::Icon &i : c.icons()) {
            if (i.kind() == AppStream::Icon::KindStock) {
                if (stockIcon.isEmpty()) {
                    stockIcon = i.name();
                }
            } else if (i.kind() == AppStream::Icon::KindCached || i.kind() == AppStream::Icon::KindLocal) {
                const QString file = i.url().isLocalFile() ? i.url().toLocalFile() : i.filename();
                const int w = int(i.width());
                if (!file.isEmpty() && QFileInfo::exists(file) && w <= 512 && w > bestWidth) {
                    bestWidth = w;
                    cachedIcon = file;
                }
            }
        }
        m.icon = !cachedIcon.isEmpty() ? QUrl::fromLocalFile(cachedIcon).toString() : stockIcon;
        {
            bool isFlatpak = false;
            for (const AppStream::Bundle &b : c.bundles()) {
                isFlatpak = isFlatpak || b.kind() == AppStream::Bundle::KindFlatpak;
            }
            const QString key = m.id + (isFlatpak ? QStringLiteral("|1") : QStringLiteral("|0"));
            if (!haveDetails.contains(key)) {
                AppDetails d = appDetailsFromComponent(c);
                d.appstreamId = m.id;
                d.flatpak = isFlatpak;
                if (!d.isEmpty()) {
                    haveDetails.insert(key);
                    details.append(std::move(d));
                }
            }
        }
        for (const QString &pkg : c.packageNames()) {
            const auto it = byPackage.constFind(pkg);
            if (it == byPackage.constEnd() || (!it->desktop && desktop)) {
                byPackage.insert(pkg, m);
            }
        }
        for (const AppStream::Bundle &b : c.bundles()) {
            if (b.kind() != AppStream::Bundle::KindFlatpak) {
                continue;
            }
            CatalogEntry e;
            e.ref = {Source::Flatpak, b.id()};
            e.name = m.name;
            e.summary = m.summary;
            e.appstreamId = m.id;
            e.launchable = m.launchable;
            e.origin = c.origin();
            e.categories = m.categories;
            e.keywords = m.keywords;
            e.icon = m.icon;
            e.publisher = m.publisher;
            e.license = m.license;
            e.homepage = m.homepage;
            e.released = m.released;
            e.version = m.version; // replaced by what the remote's own list says, when it says (addFlatpakRemoteInfo)
            e.hasAppData = true;
            flatpaks.append(e);
        }
    }
}

// AppStream gives no sizes, and only sometimes a version, but Flatpak keeps its remotes' lists on this machine: read
// those (--cached: no network).
void addFlatpakRemoteInfo(QList<CatalogEntry> &flatpaks)
{
    QHash<QString, QPair<qint64, qint64>> sizes;
    QHash<QString, QString> versions;
    for (const QString &installation : {QStringLiteral("--user"), QStringLiteral("--system")}) {
        QProcess p;
        p.start(QStringLiteral("flatpak"),
                {QStringLiteral("remote-ls"), QStringLiteral("--cached"), installation, QStringLiteral("--all"),
                 QStringLiteral("--columns=ref,installed-size,download-size,version")});
        if (p.waitForFinished(30000) && p.exitCode() == 0) {
            const QByteArray out = p.readAllStandardOutput();
            sizes.insert(CatalogIndex::parseFlatpakSizes(out));
            versions.insert(CatalogIndex::parseFlatpakVersions(out));
        } else {
            p.kill();
        }
    }
    for (CatalogEntry &e : flatpaks) {
        const auto it = sizes.constFind(e.ref.id);
        if (it != sizes.constEnd()) {
            e.installedSize = it->first;
            e.downloadSize = it->second;
        }
        const QString version = versions.value(e.ref.id);
        if (!version.isEmpty()) {
            e.version = version;
        }
    }
}

// All packages in the sync repositories; the first repository that has a name wins, as with pacman.
QList<CatalogEntry> collectPacman(const CatalogIndex::BuildOptions &o)
{
    QList<CatalogEntry> out;
    alpm_errno_t err = ALPM_ERR_OK;
    alpm_handle_t *h = alpm_initialize(o.alpmRoot.toUtf8().constData(), o.alpmDbPath.toUtf8().constData(), &err);
    if (!h) {
        return out;
    }
    QSet<QString> seen;
    for (const QString &repo : repoList(o)) {
        alpm_db_t *db = alpm_register_syncdb(h, repo.toUtf8().constData(), ALPM_SIG_USE_DEFAULT);
        if (!db) {
            continue;
        }
        for (alpm_list_t *i = alpm_db_get_pkgcache(db); i; i = i->next) {
            auto *pkg = static_cast<alpm_pkg_t *>(i->data);
            const QString name = str(alpm_pkg_get_name(pkg));
            if (seen.contains(name)) {
                continue;
            }
            seen.insert(name);
            CatalogEntry e;
            e.ref = {Source::Native, name};
            e.name = name;
            e.summary = str(alpm_pkg_get_desc(pkg));
            e.version = str(alpm_pkg_get_version(pkg));
            e.installedSize = alpm_pkg_get_isize(pkg);
            e.downloadSize = alpm_pkg_get_size(pkg);
            e.origin = repo;
            e.url = str(alpm_pkg_get_url(pkg)); // the project's homepage, as the packager gave it
            e.homepage = e.url;
            QStringList licenses;
            for (alpm_list_t *l = alpm_pkg_get_licenses(pkg); l; l = l->next) {
                licenses << str(static_cast<const char *>(l->data));
            }
            e.license = licenses.join(QStringLiteral(" AND "));
            for (alpm_list_t *g = alpm_pkg_get_groups(pkg); g; g = g->next) {
                e.keywords += str(static_cast<const char *>(g->data)) + QLatin1Char(' ');
            }
            out.append(e);
        }
    }
    alpm_release(h);
    return out;
}
} // namespace

QHash<QString, QPair<qint64, qint64>> CatalogIndex::parseFlatpakSizes(const QByteArray &output)
{
    // Sizes are written for people: "685.2 MB", with a non-breaking space, in powers of 1000.
    static const QRegularExpression size(
        QStringLiteral("^\\s*([0-9]+(?:[.,][0-9]+)?)[\\s\\x{00a0}]*([kMGT]?B|bytes?)"));
    auto bytes = [&](const QString &text) -> qint64 {
        const QRegularExpressionMatch m = size.match(text);
        if (!m.hasMatch()) {
            return 0;
        }
        const QString unit = m.captured(2);
        const double factor = unit == QLatin1String("kB")   ? 1e3
                              : unit == QLatin1String("MB") ? 1e6
                              : unit == QLatin1String("GB") ? 1e9
                              : unit == QLatin1String("TB") ? 1e12
                                                            : 1;
        return qint64(m.captured(1).replace(QLatin1Char(','), QLatin1Char('.')).toDouble() * factor);
    };
    QHash<QString, QPair<qint64, qint64>> out;
    for (const QString &line : QString::fromUtf8(output).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() >= 3) {
            QString ref = cols.at(0).trimmed();
            if (ref.count(QLatin1Char('/')) == 2) {
                ref.prepend(QStringLiteral("app/")); // some versions leave the kind off
            }
            out.insert(ref, {bytes(cols.at(1)), bytes(cols.at(2))});
        }
    }
    return out;
}

QHash<QString, QString> CatalogIndex::parseFlatpakVersions(const QByteArray &output)
{
    QHash<QString, QString> out;
    for (const QString &line : QString::fromUtf8(output).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() >= 4 && !cols.at(3).trimmed().isEmpty()) {
            QString ref = cols.at(0).trimmed();
            if (ref.count(QLatin1Char('/')) == 2) {
                ref.prepend(QStringLiteral("app/"));
            }
            out.insert(ref, cols.at(3).trimmed());
        }
    }
    return out;
}

QString CatalogIndex::normalise(const QString &s)
{
    QString n;
    for (const QChar c : s.toLower()) {
        if (c.isLetterOrNumber()) {
            n += c;
        }
    }
    return n;
}

bool CatalogIndex::exists() const
{
    return QFileInfo::exists(m_path);
}

bool CatalogIndex::schemaCurrent() const
{
    Db db(m_path);
    if (!db.ok) {
        return false;
    }
    QSqlQuery q(db.get());
    return q.exec(QStringLiteral("SELECT value FROM meta WHERE key='schema'")) && q.next() &&
           q.value(0).toInt() >= SchemaVersion;
}

void CatalogIndex::applyRatings(const QHash<QString, Rating> &ratings)
{
    Db db(m_path, false);
    if (!db.ok) {
        return;
    }
    QSqlDatabase d = db.get();
    QList<QPair<qint64, QString>> rows;
    {
        QSqlQuery q(d);
        if (!q.exec(QStringLiteral("SELECT id, appstream_id FROM entry WHERE appstream_id != ''"))) {
            return;
        }
        while (q.next()) {
            rows.append({q.value(0).toLongLong(), q.value(1).toString()});
        }
    }
    d.transaction();
    QSqlQuery u(d);
    u.prepare(QStringLiteral("UPDATE entry SET rating = ?, rating_count = ? WHERE id = ?"));
    for (const auto &[id, appId] : std::as_const(rows)) {
        const auto it = ratings.constFind(ratingKey(appId));
        u.addBindValue(it == ratings.constEnd() ? 0.0 : it->average);
        u.addBindValue(it == ratings.constEnd() ? 0 : it->count);
        u.addBindValue(id);
        u.exec();
    }
    d.commit();
}

AppDetails CatalogIndex::details(const QString &appstreamId, bool preferFlatpak) const
{
    AppDetails out;
    const QString id = cleanId(appstreamId);
    if (id.isEmpty()) {
        return out;
    }
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    QSqlQuery q(db.get());
    // The same kind of catalogue first (a Flatpak's own page from Flathub's data), then the other one.
    q.prepare(
        QStringLiteral("SELECT appstream_id, flatpak, description, developer, screenshots, links FROM app_details "
                       "WHERE appstream_id = ? ORDER BY (flatpak = ?) DESC LIMIT 1"));
    q.addBindValue(id);
    q.addBindValue(preferFlatpak ? 1 : 0);
    if (q.exec() && q.next()) {
        out.appstreamId = q.value(0).toString();
        out.flatpak = q.value(1).toInt() != 0;
        out.description = q.value(2).toString();
        out.developer = q.value(3).toString();
        out.screenshots = AppDetails::screenshotsFromJson(q.value(4).toString());
        out.links = AppDetails::linksFromJson(q.value(5).toString());
    }
    return out;
}

QDateTime CatalogIndex::builtAt() const
{
    Db db(m_path);
    if (!db.ok) {
        return {};
    }
    QSqlQuery q(db.get());
    if (q.exec(QStringLiteral("SELECT value FROM meta WHERE key='built'")) && q.next()) {
        return QDateTime::fromSecsSinceEpoch(q.value(0).toLongLong());
    }
    return {};
}

int CatalogIndex::count(int source) const
{
    Db db(m_path);
    if (!db.ok) {
        return 0;
    }
    QSqlQuery q(db.get());
    q.exec(source < 0 ? QStringLiteral("SELECT COUNT(*) FROM entry")
                      : QStringLiteral("SELECT COUNT(*) FROM entry WHERE source=%1").arg(source));
    return q.next() ? q.value(0).toInt() : 0;
}

QList<CatalogEntry> CatalogIndex::search(const QString &text, int limit, quint32 sourceMask) const
{
    QList<CatalogEntry> out;
    QStringList terms;
    for (const QString &w : text.split(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), Qt::SkipEmptyParts)) {
        terms << w;
    }
    if (terms.isEmpty()) {
        return out;
    }
    // Every word must match; the last one as a prefix so results appear while typing.
    QStringList parts;
    for (qsizetype i = 0; i < terms.size(); ++i) {
        parts << QLatin1Char('"') + terms.at(i) + QLatin1Char('"') +
                     (i == terms.size() - 1 ? QStringLiteral("*") : QString());
    }
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    QSqlQuery q(db.get());
    // bm25 weights: name matters most, then keywords, then the summary. Entries with real AppStream data and exact
    // name matches float up; lower rank is better in FTS5.
    q.prepare(QStringLiteral("SELECT e.%1, bm25(fts, 12.0, 2.0, 4.0, 1.0) - (e.has_appdata * 3.0) - (CASE WHEN "
                             "lower(e.name) = lower(?) THEN 20.0 ELSE 0 END) AS rank "
                             "FROM fts JOIN entry e ON e.id = fts.rowid WHERE fts MATCH ? AND ((1 << e.source) & ?) != "
                             "0 ORDER BY rank LIMIT ?")
                  .arg(QString::fromLatin1(Columns).replace(QStringLiteral(", "), QStringLiteral(", e."))));
    q.addBindValue(text.trimmed());
    q.addBindValue(parts.join(QLatin1Char(' ')));
    q.addBindValue(sourceMask);
    q.addBindValue(limit);
    if (!q.exec()) {
        qWarning("catalog search failed: %s", qPrintable(q.lastError().text()));
        return out;
    }
    while (q.next()) {
        out.append(fromRow(q));
    }
    return out;
}

namespace
{
// "instr(';'||categories||';', ';X;')>0 OR ..." with one bound value per category.
QString categoryClause(qsizetype n, bool invert)
{
    if (invert) {
        return QStringLiteral("NOT ") + categoryClause(n, false);
    }
    QStringList parts;
    for (qsizetype i = 0; i < n; ++i) {
        parts << QStringLiteral("instr(';'||COALESCE(categories,'')||';', ?) > 0");
    }
    return QLatin1Char('(') + parts.join(QStringLiteral(" OR ")) + QLatin1Char(')');
}
} // namespace

int CatalogIndex::categoryCount(const QStringList &raw, quint32 sourceMask, bool invert) const
{
    if (raw.isEmpty()) {
        return 0;
    }
    Db db(m_path);
    if (!db.ok) {
        return 0;
    }
    QSqlQuery q(db.get());
    q.prepare(QStringLiteral("SELECT COUNT(DISTINCT COALESCE(NULLIF(appstream_id,''), norm_name)) FROM entry WHERE "
                             "((1 << source) & ?) != 0 AND ") +
              categoryClause(raw.size(), invert));
    q.addBindValue(sourceMask);
    for (const QString &c : raw) {
        q.addBindValue(QString(QLatin1Char(';') + c + QLatin1Char(';')));
    }
    return (q.exec() && q.next()) ? q.value(0).toInt() : 0;
}

QList<CatalogEntry> CatalogIndex::inCategory(const QStringList &raw, const QString &filter, int limit,
                                             quint32 sourceMask, bool invert) const
{
    QList<CatalogEntry> out;
    if (raw.isEmpty()) {
        return out;
    }
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    const QString f = filter.trimmed();
    QSqlQuery q(db.get());
    q.prepare(
        QStringLiteral("SELECT %1 FROM entry WHERE ((1 << source) & ?) != 0 AND ").arg(QString::fromLatin1(Columns)) +
        categoryClause(raw.size(), invert) +
        (f.isEmpty()
             ? QString()
             : QStringLiteral(" AND (instr(lower(name), lower(?)) > 0 OR instr(lower(keywords), lower(?)) > 0)")) +
        QStringLiteral(" ORDER BY lower(name), source LIMIT ?"));
    q.addBindValue(sourceMask);
    for (const QString &c : raw) {
        q.addBindValue(QString(QLatin1Char(';') + c + QLatin1Char(';')));
    }
    if (!f.isEmpty()) {
        q.addBindValue(f);
        q.addBindValue(f);
    }
    q.addBindValue(limit);
    if (!q.exec()) {
        qWarning("catalog category query failed: %s", qPrintable(q.lastError().text()));
        return out;
    }
    while (q.next()) {
        out.append(fromRow(q));
    }
    return out;
}

QList<CatalogEntry> CatalogIndex::desktopApps(quint32 sourceMask) const
{
    QList<CatalogEntry> out;
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    QSqlQuery q(db.get());
    q.prepare(QStringLiteral("SELECT %1 FROM entry WHERE ((1 << source) & ?) != 0 AND appstream_id != '' AND "
                             "categories != '' ORDER BY lower(name), source")
                  .arg(QLatin1String(Columns)));
    q.addBindValue(sourceMask);
    if (q.exec()) {
        while (q.next()) {
            out.append(fromRow(q));
        }
    }
    return out;
}

QList<CatalogEntry> CatalogIndex::related(const CatalogEntry &entry) const
{
    QList<CatalogEntry> out;
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    QSqlQuery q(db.get());
    const QString id = cleanId(entry.appstreamId);
    const QString norm = normalise(entry.name);
    q.prepare(QStringLiteral("SELECT %1 FROM entry WHERE (appstream_id != '' AND appstream_id = ?) OR (launchable != "
                             "'' AND launchable = ?) OR norm_name = ?")
                  .arg(QLatin1String(Columns)));
    q.addBindValue(id);
    q.addBindValue(entry.launchable);
    q.addBindValue(norm);
    if (q.exec()) {
        while (q.next()) {
            out.append(fromRow(q));
        }
    }
    return out;
}

CatalogEntry CatalogIndex::find(Source source, const QString &ref) const
{
    Db db(m_path);
    if (!db.ok) {
        return {};
    }
    QSqlQuery q(db.get());
    q.prepare(QStringLiteral("SELECT %1 FROM entry WHERE source=? AND ref=?").arg(QLatin1String(Columns)));
    q.addBindValue(int(source));
    q.addBindValue(ref);
    return q.exec() && q.next() ? fromRow(q) : CatalogEntry{};
}

QList<CatalogEntry> CatalogIndex::cachedSnaps(const QString &query, qint64 maxAgeSeconds) const
{
    return cachedEntries(Source::Snap, query, maxAgeSeconds);
}

void CatalogIndex::cacheSnaps(const QString &query, const QList<CatalogEntry> &entries)
{
    cacheEntries(Source::Snap, query, entries);
}

namespace
{
// Snap answers keep the bare query as their key (as they always have); other online sources get a prefix.
QString cacheKey(Source source, const QString &query)
{
    return source == Source::Snap ? query.toLower() : QString::number(int(source)) + QLatin1Char(':') + query.toLower();
}
} // namespace

QList<CatalogEntry> CatalogIndex::cachedEntries(Source source, const QString &query, qint64 maxAgeSeconds) const
{
    QList<CatalogEntry> out;
    Db db(m_path);
    if (!db.ok) {
        return out;
    }
    const QString key = cacheKey(source, query);
    QSqlQuery q(db.get());
    q.prepare(QStringLiteral("SELECT fetched FROM snap_cache WHERE query = ?"));
    q.addBindValue(key);
    if (!q.exec() || !q.next() || QDateTime::currentSecsSinceEpoch() - q.value(0).toLongLong() > maxAgeSeconds) {
        return out;
    }
    QSqlQuery r(db.get());
    r.prepare(
        QStringLiteral("SELECT %1 FROM entry WHERE source=%2 AND ref IN (SELECT ref FROM snap_results WHERE query = ?)")
            .arg(QLatin1String(Columns))
            .arg(int(source)));
    r.addBindValue(key);
    if (r.exec()) {
        while (r.next()) {
            out.append(fromRow(r));
        }
    }
    return out;
}

void CatalogIndex::cacheEntries(Source source, const QString &query, const QList<CatalogEntry> &entries)
{
    Db db(m_path, false);
    if (!db.ok) {
        return;
    }
    const QString key = cacheKey(source, query);
    QSqlDatabase d = db.get();
    d.transaction();
    QSqlQuery q(d);
    for (const CatalogEntry &e : entries) {
        q.prepare(QStringLiteral("DELETE FROM entry WHERE source=? AND ref=?"));
        q.addBindValue(int(source));
        q.addBindValue(e.ref.id);
        q.exec();
        q.prepare(QStringLiteral(
            "INSERT INTO entry(source, ref, name, summary, appstream_id, launchable, version, isize, dsize, origin, "
            "categories, keywords, icon, publisher, confinement, has_appdata, base, url, details, license, rating, "
            "rating_count, released, homepage, norm_name) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
        insertEntry(q, e);
    }
    d.commit();
    d.transaction();
    QSqlQuery del(d);
    del.prepare(QStringLiteral("DELETE FROM snap_results WHERE query = ?"));
    del.addBindValue(key);
    del.exec();
    for (const CatalogEntry &e : entries) {
        QSqlQuery ins(d);
        ins.prepare(QStringLiteral("INSERT OR IGNORE INTO snap_results(query, ref) VALUES(?, ?)"));
        ins.addBindValue(key);
        ins.addBindValue(e.ref.id);
        ins.exec();
    }
    QSqlQuery meta(d);
    meta.prepare(QStringLiteral("INSERT OR REPLACE INTO snap_cache(query, fetched) VALUES(?, ?)"));
    meta.addBindValue(key);
    meta.addBindValue(QDateTime::currentSecsSinceEpoch());
    meta.exec();
    d.commit();
    QSqlQuery rebuild(d);
    rebuild.exec(QStringLiteral("INSERT INTO fts(fts) VALUES('rebuild')"));
}

bool CatalogIndex::rebuild(const QString &path, const BuildOptions &opt, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error) {
            *error = m;
        }
        return false;
    };
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString tmp = path + QStringLiteral(".new");
    QFile::remove(tmp);

    QList<CatalogEntry> entries;
    QHash<QString, AppMeta> meta;
    QList<CatalogEntry> flatpaks;
    QList<AppDetails> details;
    if (opt.readAppStream) {
        collectAppStream(meta, flatpaks, details);
        addFlatpakRemoteInfo(flatpaks);
    }
    if (opt.readPacman) {
        entries = collectPacman(opt);
        for (CatalogEntry &e : entries) {
            const auto it = meta.constFind(e.ref.id);
            if (it != meta.constEnd()) {
                e.hasAppData = true;
                e.name = it->name.isEmpty() ? e.name : it->name;
                e.summary = it->summary.isEmpty() ? e.summary : it->summary;
                e.appstreamId = it->id;
                e.launchable = it->launchable;
                e.categories = it->categories;
                e.keywords += it->keywords;
                e.icon = it->icon;
                e.publisher = it->publisher;
                e.released = it->released;
                if (e.license.isEmpty()) {
                    e.license = it->license;
                }
                if (e.homepage.isEmpty()) {
                    e.homepage = it->homepage;
                }
            }
        }
    }
    entries += flatpaks;
    entries += opt.extra;
    details += opt.extraDetails;
    applyRatingsTo(entries, opt.ratings);

    {
        Db db(tmp, false);
        if (!db.ok) {
            return fail(QStringLiteral("Could not create the catalogue database"));
        }
        QSqlDatabase d = db.get();
        QSqlQuery q(d);
        const QStringList schema{
            QStringLiteral("CREATE TABLE entry(id INTEGER PRIMARY KEY, source INT NOT NULL, ref TEXT NOT NULL, name "
                           "TEXT, summary TEXT, appstream_id TEXT, launchable TEXT, version TEXT, "
                           "isize INT, dsize INT, origin TEXT, categories TEXT, keywords TEXT, icon TEXT, publisher "
                           "TEXT, confinement TEXT, has_appdata INT, base TEXT, url TEXT, details TEXT, license TEXT, "
                           "rating REAL, rating_count INT, released INT, homepage TEXT, "
                           "norm_name TEXT)"),
            QStringLiteral("CREATE INDEX entry_ref ON entry(source, ref)"),
            QStringLiteral("CREATE INDEX entry_appstream ON entry(appstream_id)"),
            QStringLiteral("CREATE INDEX entry_launch ON entry(launchable)"),
            QStringLiteral("CREATE INDEX entry_norm ON entry(norm_name)"),
            QStringLiteral("CREATE VIRTUAL TABLE fts USING fts5(name, summary, keywords, ref, content='entry', "
                           "content_rowid='id', tokenize='unicode61 remove_diacritics 2', prefix='2 3')"),
            QStringLiteral("CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT)"),
            QStringLiteral("CREATE TABLE snap_cache(query TEXT PRIMARY KEY, fetched INT)"),
            QStringLiteral("CREATE TABLE snap_results(query TEXT, ref TEXT, PRIMARY KEY(query, ref))"),
            QStringLiteral("CREATE TABLE app_details(appstream_id TEXT NOT NULL, flatpak INT NOT NULL, description "
                           "TEXT, developer TEXT, screenshots TEXT, links TEXT, PRIMARY KEY(appstream_id, flatpak))"),
        };
        for (const QString &s : schema) {
            if (!q.exec(s)) {
                return fail(q.lastError().text());
            }
        }
        d.transaction();
        q.prepare(QStringLiteral(
            "INSERT INTO entry(source, ref, name, summary, appstream_id, launchable, version, isize, dsize, origin, "
            "categories, keywords, icon, publisher, confinement, has_appdata, base, url, details, license, rating, "
            "rating_count, released, homepage, norm_name) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
        for (const CatalogEntry &e : std::as_const(entries)) {
            insertEntry(q, e);
        }
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO app_details(appstream_id, flatpak, description, developer, "
                                 "screenshots, links) VALUES(?,?,?,?,?,?)"));
        for (const AppDetails &a : std::as_const(details)) {
            q.addBindValue(cleanId(a.appstreamId));
            q.addBindValue(a.flatpak ? 1 : 0);
            q.addBindValue(a.description);
            q.addBindValue(a.developer);
            q.addBindValue(a.screenshotsJson());
            q.addBindValue(a.linksJson());
            q.exec();
        }
        d.commit();
        q.exec(QStringLiteral("INSERT INTO fts(fts) VALUES('rebuild')"));
        q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES('built', ?)"));
        q.addBindValue(QDateTime::currentSecsSinceEpoch());
        q.exec();
        q.exec(QStringLiteral("INSERT INTO meta(key, value) VALUES('schema', '%1')").arg(SchemaVersion));
    }
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        return fail(QStringLiteral("Could not move the new catalogue into place"));
    }
    return true;
}
} // namespace Wrangler

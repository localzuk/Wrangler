// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImageUpdater.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include <memory>

namespace Wrangler
{
UpdateInfo parseUpdateInfo(const QString &raw)
{
    UpdateInfo info;
    info.raw = raw;
    const QStringList parts = raw.split(QLatin1Char('|'));
    if (parts.size() >= 5 && parts[0] == QLatin1String("gh-releases-zsync")) {
        info.kind = UpdateInfo::GitHubReleases;
        info.user = parts[1];
        info.repo = parts[2];
        info.tag = parts[3];
        info.assetGlob = parts[4];
    } else if (parts.size() >= 2 && parts[0] == QLatin1String("zsync")) {
        info.kind = UpdateInfo::Zsync;
        info.zsyncUrl = parts[1];
    }
    return info;
}

ZsyncHeader parseZsyncHeader(const QByteArray &data)
{
    ZsyncHeader h;
    const qsizetype end = data.indexOf("\n\n");
    if (!data.startsWith("zsync:") || end < 0) {
        return h;
    }
    for (const QByteArray &line : data.left(end).split('\n')) {
        const qsizetype colon = line.indexOf(':');
        if (colon < 0) {
            continue;
        }
        const QByteArray key = line.left(colon).trimmed(), value = line.mid(colon + 1).trimmed();
        if (key == "Filename") {
            h.fileName = QString::fromUtf8(value);
        } else if (key == "URL") {
            h.url = QString::fromUtf8(value);
        } else if (key == "SHA-1") {
            h.sha1 = QString::fromLatin1(value).toLower();
        } else if (key == "Length") {
            bool ok = false;
            const qint64 n = value.toLongLong(&ok);
            h.length = ok && n >= 0 ? n : -1;
        }
    }
    h.ok = h.length >= 0;
    return h;
}

QString verifyDownload(const QString &file, const UpdateCheck &expected)
{
    const qint64 size = QFileInfo(file).size();
    if (expected.size > 0 && size != expected.size) {
        return QObject::tr("The download is incomplete (%1 of %2 bytes); nothing was changed")
            .arg(size)
            .arg(expected.size);
    }
    if (expected.sha256.isEmpty() && expected.sha1.isEmpty()) {
        return {};
    }
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        return QObject::tr("The download could not be read back to check it; nothing was changed");
    }
    QCryptographicHash h256(QCryptographicHash::Sha256), h1(QCryptographicHash::Sha1);
    while (!f.atEnd()) {
        const QByteArray chunk = f.read(1 << 20);
        if (chunk.isEmpty()) {
            return QObject::tr("The download could not be read back to check it; nothing was changed");
        }
        h256.addData(chunk);
        h1.addData(chunk);
    }
    if (!expected.sha256.isEmpty() && QString::fromLatin1(h256.result().toHex()) != expected.sha256.toLower()) {
        return QObject::tr("The download does not match the checksum the release publishes (SHA-256); nothing was "
                           "changed");
    }
    if (!expected.sha1.isEmpty() && QString::fromLatin1(h1.result().toHex()) != expected.sha1.toLower()) {
        return QObject::tr("The download does not match the checksum in its .zsync file (SHA-1); nothing was changed");
    }
    return {};
}

AppImageUpdater::AppImageUpdater(const AppImageManager &manager, QObject *parent) : QObject(parent), m_manager(manager)
{
    qRegisterMetaType<Wrangler::UpdateCheck>();
    qRegisterMetaType<Wrangler::OpResult>();
}

void AppImageUpdater::emitFailure(const QString &path, const QString &error)
{
    UpdateCheck c;
    c.error = error;
    Q_EMIT checked(path, c);
}

namespace
{
QNetworkRequest request(const QUrl &url, bool github)
{
    QNetworkRequest r(url);
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30000);
    if (github) {
        r.setRawHeader("Accept", "application/vnd.github+json");
    }
    return r;
}

bool allowedScheme(const QUrl &u)
{
    return u.scheme() == QLatin1String("https") ||
           (u.scheme() == QLatin1String("http") &&
            (u.host() == QLatin1String("127.0.0.1") || u.host() == QLatin1String("localhost")));
}
} // namespace

void AppImageUpdater::check(const QString &path)
{
    const UpdateInfo info = parseUpdateInfo(readUpdateInformation(path));
    if (info.kind == UpdateInfo::None && isCurseForge(path)) {
        checkCurseForge(path);
        return;
    }
    if (info.kind == UpdateInfo::None) {
        emitFailure(path, info.raw.isEmpty() ? tr("This AppImage does not say where its updates come from.")
                                             : tr("Unsupported update information: %1").arg(info.raw));
        return;
    }
    if (info.kind == UpdateInfo::GitHubReleases) {
        const QString tagPath = (info.tag == QLatin1String("latest") || info.tag.isEmpty())
                                    ? QStringLiteral("latest")
                                    : QStringLiteral("tags/") + info.tag;
        const QUrl url(QStringLiteral("%1/repos/%2/%3/releases/%4").arg(m_apiBase, info.user, info.repo, tagPath));
        if (!allowedScheme(url)) {
            emitFailure(path, tr("Refusing to contact %1").arg(url.toString()));
            return;
        }
        QNetworkReply *reply = m_net.get(request(url, true));
        connect(reply, &QNetworkReply::finished, this,
                [this, path, info, reply] { finishCheckGitHub(path, info, reply); });
        return;
    }
    QString image = info.zsyncUrl;
    if (image.endsWith(QLatin1String(".zsync"))) {
        image.chop(6);
    }
    const QUrl zsyncUrl(info.zsyncUrl);
    if (!allowedScheme(QUrl(image)) || !allowedScheme(zsyncUrl)) {
        emitFailure(path, tr("Refusing to contact %1").arg(image));
        return;
    }
    // The .zsync control file starts with the exact length and SHA-1 of the image: read just that header (the
    // block checksums after it can be large), and fall back to a plain HEAD request if there is none.
    QNetworkReply *z = m_net.get(request(zsyncUrl, false));
    auto header = std::make_shared<QByteArray>();
    connect(z, &QNetworkReply::readyRead, this, [z, header] {
        *header += z->readAll();
        if (header->contains("\n\n") || header->size() > 64 * 1024) {
            z->abort();
        }
    });
    connect(z, &QNetworkReply::finished, this, [this, path, z, header, image, zsyncUrl] {
        z->deleteLater();
        *header += z->readAll();
        const int status = z->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        ZsyncHeader h = (status == 200 || status == 0) ? parseZsyncHeader(*header) : ZsyncHeader();
        QString target = image;
        if (h.ok && !h.url.isEmpty()) {
            const QUrl resolved = zsyncUrl.resolved(QUrl(h.url));
            if (allowedScheme(resolved)) {
                target = resolved.toString();
            }
        }
        checkZsyncImage(path, target, h);
    });
}

void AppImageUpdater::checkZsyncImage(const QString &path, const QString &image, const ZsyncHeader &header)
{
    QNetworkReply *reply = m_net.head(request(QUrl(image), false));
    connect(reply, &QNetworkReply::finished, this,
            [this, path, reply, image, header] { finishCheckZsync(path, reply, image, header); });
}

void AppImageUpdater::finishCheckGitHub(const QString &path, const UpdateInfo &info, QNetworkReply *reply)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        emitFailure(path, tr("Could not reach the release server: %1").arg(reply->errorString()));
        return;
    }
    const QJsonObject rel = QJsonDocument::fromJson(reply->readAll()).object();
    const QString tag = rel.value(QLatin1String("tag_name")).toString();
    // The embedded pattern names the .zsync file; the AppImage itself is the same name without it.
    QString pattern = info.assetGlob;
    if (pattern.endsWith(QLatin1String(".zsync"))) {
        pattern.chop(6);
    }
    const QRegularExpression glob(QRegularExpression::wildcardToRegularExpression(pattern));
    UpdateCheck c;
    for (const QJsonValue &v : rel.value(QLatin1String("assets")).toArray()) {
        const QJsonObject a = v.toObject();
        const QString name = a.value(QLatin1String("name")).toString();
        if (name.endsWith(QLatin1String(".zsync")) || !glob.match(name).hasMatch()) {
            continue;
        }
        c.latestName = name;
        c.downloadUrl = a.value(QLatin1String("browser_download_url")).toString();
        c.size = a.value(QLatin1String("size")).toVariant().toLongLong();
        const QString digest = a.value(QLatin1String("digest")).toString(); // "sha256:<hex>", newer releases
        if (digest.startsWith(QLatin1String("sha256:"))) {
            c.sha256 = digest.mid(7).toLower();
        }
        break;
    }
    c.tag = tag;
    if (c.latestName.isEmpty()) {
        c.error = tr("The latest release has no file matching %1").arg(pattern);
        Q_EMIT checked(path, c);
        return;
    }
    c.ok = true;

    // Decide whether it is newer: what we installed last time if we know, else the file as it is on disk.
    const QStringList installed = m_manager.installedAsset(path);
    if (!installed.isEmpty() && !installed.first().isEmpty()) {
        c.available =
            installed.at(0) != c.latestName || installed.at(2) != c.tag || installed.at(1) != QString::number(c.size);
        c.note = tr("Compared with the version Wrangler installed last time");
    } else {
        const QFileInfo fi(path);
        // Not installed through Wrangler yet: a different file name or size from the latest release means newer.
        // A renamed local file can therefore show a false "update available"; after one update it is exact.
        c.available = fi.fileName() != c.latestName || fi.size() != c.size;
        c.note = tr("Compared with the file on disk (name and size)");
    }
    Q_EMIT checked(path, c);
}

void AppImageUpdater::finishCheckZsync(const QString &path, QNetworkReply *reply, const QString &imageUrl,
                                       const ZsyncHeader &header)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        emitFailure(path, tr("Could not reach the update server: %1").arg(reply->errorString()));
        return;
    }
    UpdateCheck c;
    c.ok = true;
    c.downloadUrl = imageUrl;
    c.latestName = QUrl(imageUrl).fileName();
    c.size = header.ok ? header.length : reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    c.sha1 = header.sha1;
    const QStringList installed = m_manager.installedAsset(path);
    const qint64 known =
        (!installed.isEmpty() && !installed.at(1).isEmpty()) ? installed.at(1).toLongLong() : QFileInfo(path).size();
    c.available = c.size > 0 && c.size != known;
    c.note = header.ok ? tr("Compared by file size (from its .zsync file)") : tr("Compared by file size");
    Q_EMIT checked(path, c);
}

bool AppImageUpdater::isCurseForge(const QString &path)
{
    return QFileInfo(path).fileName().contains(QLatin1String("curseforge"), Qt::CaseInsensitive);
}

CurseForgePending readCurseForgePending(const QString &cacheHome)
{
    CurseForgePending p;
    const QString cache =
        cacheHome.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) : cacheHome;
    const QString dir = cache + QStringLiteral("/curseforge-updater/pending");
    QFile f(dir + QStringLiteral("/update-info.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return p;
    }
    const QJsonObject meta = QJsonDocument::fromJson(f.readAll()).object();
    const QString name = meta.value(QLatin1String("fileName")).toString();
    // Only the file name CurseForge gives its own downloads, so a crafted file cannot point anywhere else.
    static const QRegularExpression safeName(QStringLiteral("^CurseForge-([0-9][0-9.]*-[0-9]+)\\.AppImage$"));
    const auto m = safeName.match(name);
    const QFileInfo file(dir + QLatin1Char('/') + name);
    if (!m.hasMatch() || !file.isFile() || file.size() <= 0) {
        return p;
    }
    p.valid = true;
    p.file = file.absoluteFilePath();
    p.name = name;
    p.tag = m.captured(1);
    p.sha512 = meta.value(QLatin1String("sha512")).toString();
    p.size = file.size();
    return p;
}

void AppImageUpdater::checkCurseForge(const QString &path)
{
    const QFileInfo installed(path);
    const QStringList remembered = m_manager.installedAsset(path);
    const qint64 known =
        (!remembered.isEmpty() && !remembered.at(1).isEmpty()) ? remembered.at(1).toLongLong() : installed.size();

    // 1. An update CurseForge has already downloaded itself and is waiting to apply at its next start.
    const CurseForgePending waiting = readCurseForgePending(m_cacheHome);
    if (waiting.valid) {
        UpdateCheck c;
        c.ok = true;
        c.downloadUrl = QUrl::fromLocalFile(waiting.file).toString();
        c.latestName = installed.fileName(); // it takes the place of the file in the library, under the same name
        c.size = waiting.size;
        c.sha512 = waiting.sha512;
        c.tag = waiting.tag;
        c.available = c.size != known;
        c.note = tr("CurseForge has already downloaded version %1 itself and would apply it the next time it starts. "
                    "Updating here puts that same file in place now, checked against the checksum CurseForge "
                    "recorded for it.")
                     .arg(c.tag);
        Q_EMIT checked(path, c);
        return;
    }

    // 2. Nothing waiting: compare what CurseForge publishes as the latest download with this copy.
    const QUrl url(m_curseForgeUrl);
    if (!allowedScheme(url)) {
        emitFailure(path, tr("Refusing to contact %1").arg(url.toString()));
        return;
    }
    QNetworkReply *reply = m_net.head(request(url, false));
    connect(reply, &QNetworkReply::finished, this, [this, path, reply, installed, known, url] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emitFailure(path, tr("Could not reach CurseForge's download server: %1").arg(reply->errorString()));
            return;
        }
        UpdateCheck c;
        c.ok = true;
        c.downloadUrl = url.toString();
        c.latestName = installed.fileName();
        c.size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        const QDateTime published = reply->header(QNetworkRequest::LastModifiedHeader).toDateTime();
        c.tag = published.isValid() ? published.toLocalTime().date().toString(Qt::ISODate) : QString();
        // A different size, and published after this copy was last written: newer. Either alone is not enough, as a
        // file copied or restored later has a new date, and a rebuild can keep its size.
        c.available = c.size > 0 && c.size != known && (!published.isValid() || published > installed.lastModified());
        c.note = tr("CurseForge publishes no version number for its download, so this compares the size and date of "
                    "its current download with your copy.");
        Q_EMIT checked(path, c);
    });
}

void AppImageUpdater::installLocalUpdate(const QString &path, const UpdateCheck &check)
{
    OpResult r;
    const QString fileName = QFileInfo(check.latestName).fileName();
    const QFileInfo source(QUrl(check.downloadUrl).toLocalFile());
    // Only the file CurseForge itself put in its cache: never an arbitrary path.
    const QString cache =
        m_cacheHome.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) : m_cacheHome;
    const QString pendingDir = QDir(cache + QStringLiteral("/curseforge-updater/pending")).canonicalPath();
    if (pendingDir.isEmpty() || source.canonicalPath() != pendingDir || !source.isFile() || fileName.isEmpty() ||
        fileName.startsWith(QLatin1Char('.'))) {
        r.message = tr("Refusing to use this file");
        Q_EMIT updated(path, r);
        return;
    }
    QDir().mkpath(m_manager.paths().updateDir());
    const QString part = m_manager.paths().updateDir() + QLatin1Char('/') + fileName + QStringLiteral(".part");
    QFile::remove(part);
    // A copy, not a move: if anything fails, CurseForge's own pending update is untouched.
    if (!QFile::copy(source.absoluteFilePath(), part)) {
        r.message =
            tr("Could not copy the downloaded update into %1; nothing was changed").arg(m_manager.paths().updateDir());
        Q_EMIT updated(path, r);
        return;
    }
    QString mismatch = verifyDownload(part, check);
    if (mismatch.isEmpty() && !check.sha512.isEmpty()) {
        QFile f(part);
        QCryptographicHash h(QCryptographicHash::Sha512);
        if (!f.open(QIODevice::ReadOnly) || !h.addData(&f) ||
            QString::fromLatin1(h.result().toBase64()) != check.sha512) {
            mismatch = tr("The update does not match the checksum CurseForge recorded for it; nothing was changed");
        }
    }
    if (!mismatch.isEmpty()) {
        QFile::remove(part);
        r.message = mismatch;
        Q_EMIT updated(path, r);
        return;
    }
    r = m_manager.installUpdate(path, part, fileName, check.latestName, check.size, check.tag);
    if (!r.ok) {
        QFile::remove(part);
    } else {
        // It is applied, so CurseForge has nothing left to apply.
        QFile::remove(source.absoluteFilePath());
        QFile::remove(source.absolutePath() + QStringLiteral("/update-info.json"));
    }
    Q_EMIT updated(path, r);
}

void AppImageUpdater::update(const QString &path, const UpdateCheck &check)
{
    if (check.downloadUrl.startsWith(QLatin1String("file:"))) {
        installLocalUpdate(path, check);
        return;
    }
    auto fail = [&](const QString &msg) {
        OpResult r;
        r.message = msg;
        Q_EMIT updated(path, r);
    };
    if (m_active.contains(path)) {
        fail(tr("An update for this app is already running"));
        return;
    }
    const QUrl url(check.downloadUrl);
    const QString fileName = QFileInfo(check.latestName).fileName();
    if (!allowedScheme(url) || fileName.isEmpty() || fileName.startsWith(QLatin1Char('.')) ||
        fileName != check.latestName) {
        fail(tr("Refusing to download from this address"));
        return;
    }
    QDir().mkpath(m_manager.paths().updateDir());
    auto *d = new Download;
    d->path = path;
    d->check = check;
    d->file = new QFile(m_manager.paths().updateDir() + QLatin1Char('/') + fileName + QStringLiteral(".part"));
    if (!d->file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("Could not write to %1").arg(m_manager.paths().updateDir()));
        delete d->file;
        delete d;
        return;
    }
    d->reply = m_net.get(request(url, false));
    d->reply->setReadBufferSize(1 << 20);
    m_active.insert(path, d);

    auto write = [d] {
        const QByteArray chunk = d->reply->readAll();
        if (!d->writeFailed && d->file->write(chunk) != chunk.size()) {
            d->writeFailed = true; // disk full, say: never install what we could not store
            d->reply->abort();
        }
    };
    connect(d->reply, &QNetworkReply::readyRead, this, write);
    connect(d->reply, &QNetworkReply::downloadProgress, this,
            [this, path](qint64 got, qint64 total) { Q_EMIT progress(path, got, total); });
    connect(d->reply, &QNetworkReply::finished, this, [this, d, path, fileName, write] {
        write();
        const bool flushed = d->file->flush();
        d->file->close();
        const bool netOk = d->reply->error() == QNetworkReply::NoError;
        const QString err = d->reply->errorString();
        d->reply->deleteLater();
        OpResult r;
        const QString mismatch =
            netOk && !d->writeFailed && flushed ? verifyDownload(d->file->fileName(), d->check) : QString();
        if (d->writeFailed || !flushed) {
            QFile::remove(d->file->fileName());
            r.message =
                tr("The download could not be saved in %1; nothing was changed").arg(m_manager.paths().updateDir());
        } else if (!netOk) {
            QFile::remove(d->file->fileName());
            r.message = tr("The download failed: %1").arg(err);
        } else if (!mismatch.isEmpty()) {
            QFile::remove(d->file->fileName());
            r.message = mismatch;
        } else {
            // installUpdate checks the file really is an AppImage before touching anything.
            r = m_manager.installUpdate(path, d->file->fileName(), fileName, d->check.latestName, d->check.size,
                                        d->check.tag);
            if (!r.ok) {
                QFile::remove(d->file->fileName());
            }
        }
        delete d->file;
        m_active.remove(path);
        delete d;
        Q_EMIT updated(path, r);
    });
}
} // namespace Wrangler

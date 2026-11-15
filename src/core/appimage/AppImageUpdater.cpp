// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/AppImageUpdater.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>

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
    const QUrl url(image);
    if (!allowedScheme(url)) {
        emitFailure(path, tr("Refusing to contact %1").arg(image));
        return;
    }
    QNetworkReply *reply = m_net.head(request(url, false));
    connect(reply, &QNetworkReply::finished, this,
            [this, path, reply, image] { finishCheckZsync(path, reply, image); });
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

void AppImageUpdater::finishCheckZsync(const QString &path, QNetworkReply *reply, const QString &imageUrl)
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
    c.size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    const QStringList installed = m_manager.installedAsset(path);
    const qint64 known =
        (!installed.isEmpty() && !installed.at(1).isEmpty()) ? installed.at(1).toLongLong() : QFileInfo(path).size();
    c.available = c.size > 0 && c.size != known;
    c.note = tr("Compared by file size");
    Q_EMIT checked(path, c);
}

void AppImageUpdater::update(const QString &path, const UpdateCheck &check)
{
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

    connect(d->reply, &QNetworkReply::readyRead, this, [d] { d->file->write(d->reply->readAll()); });
    connect(d->reply, &QNetworkReply::downloadProgress, this,
            [this, path](qint64 got, qint64 total) { Q_EMIT progress(path, got, total); });
    connect(d->reply, &QNetworkReply::finished, this, [this, d, path, fileName] {
        d->file->write(d->reply->readAll());
        d->file->close();
        const bool netOk = d->reply->error() == QNetworkReply::NoError;
        const QString err = d->reply->errorString();
        d->reply->deleteLater();
        OpResult r;
        if (!netOk) {
            QFile::remove(d->file->fileName());
            r.message = tr("The download failed: %1").arg(err);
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

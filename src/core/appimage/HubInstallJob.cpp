// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appimage/HubInstallJob.h"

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
#include <QUrl>

namespace Wrangler
{
namespace
{
bool allowed(const QUrl &u)
{
    return u.scheme() == QLatin1String("https") ||
           (u.scheme() == QLatin1String("http") &&
            (u.host() == QLatin1String("127.0.0.1") || u.host() == QLatin1String("localhost")));
}

QNetworkRequest request(const QUrl &url)
{
    QNetworkRequest r(url);
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Wrangler"));
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30000);
    r.setRawHeader("Accept", "application/vnd.github+json");
    return r;
}
} // namespace

HubInstallJob::HubInstallJob(const AppImagePaths &paths, const QString &repo, const QString &displayName,
                             bool addToMenu, QObject *parent)
    : Job(parent), m_paths(paths), m_manager(paths), m_repo(repo), m_display(displayName), m_addToMenu(addToMenu)
{
}

HubInstallJob *HubInstallJob::official(const AppImagePaths &paths, const QString &url, const QString &fileName,
                                       const QString &displayName, bool addToMenu, QObject *parent)
{
    auto *job = new HubInstallJob(paths, QString(), displayName, addToMenu, parent);
    job->m_directUrl = url;
    job->m_directName = fileName;
    return job;
}

QString HubInstallJob::pickAsset(const QStringList &names)
{
    static const QRegularExpression wrongArch(
        QStringLiteral("(aarch64|arm64|armhf|armv|i386|i686|ia32|win|mac|darwin)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rightArch(QStringLiteral("(x86[_-]64|amd64|x64)"),
                                              QRegularExpression::CaseInsensitiveOption);
    QString fallback;
    for (const QString &n : names) {
        if (!n.endsWith(QLatin1String(".AppImage"), Qt::CaseInsensitive) || wrongArch.match(n).hasMatch()) {
            continue;
        }
        if (rightArch.match(n).hasMatch()) {
            return n;
        }
        if (fallback.isEmpty()) {
            fallback = n;
        }
    }
    return fallback;
}

void HubInstallJob::fail(const QString &why)
{
    log(why);
    finish({false, why});
}

void HubInstallJob::start()
{
    if (!m_directUrl.isEmpty()) {
        log(tr("Downloading %1 from its publisher's own download address, %2. The publisher gives no checksum to "
               "check it against, so Wrangler checks that it is a real AppImage and shows its SHA-256. It is never "
               "run by Wrangler.")
                .arg(m_display, QUrl(m_directUrl).host()));
        downloadAsset(m_directName, m_directUrl);
        return;
    }
    static const QRegularExpression repoRe(QStringLiteral("^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$"));
    if (!repoRe.match(m_repo).hasMatch()) {
        fail(tr("%1 does not list a GitHub project Wrangler can download from").arg(m_display));
        return;
    }
    log(tr("Community catalogue entry (unverified): nobody has checked %1. Wrangler will download it but never run it.")
            .arg(m_display));
    const QUrl url(QStringLiteral("%1/repos/%2/releases/latest").arg(m_apiBase, m_repo));
    if (!allowed(url)) {
        fail(tr("Refusing to contact %1").arg(url.toString()));
        return;
    }
    log(tr("looking up the latest release of %1").arg(m_repo));
    m_reply = m_net.get(request(url));
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        if (m_cancelled) {
            finish({false, tr("Cancelled")});
            return;
        }
        if (r->error() != QNetworkReply::NoError) {
            fail(tr("Could not reach the release server: %1").arg(r->errorString()));
            return;
        }
        QHash<QString, QJsonObject> assets;
        QStringList names;
        for (const QJsonValue &v :
             QJsonDocument::fromJson(r->readAll()).object().value(QLatin1String("assets")).toArray()) {
            const QJsonObject a = v.toObject();
            const QString n = a.value(QLatin1String("name")).toString();
            assets.insert(n, a);
            names << n;
        }
        const QString pick = pickAsset(names);
        if (pick.isEmpty()) {
            fail(tr("The latest release has no x86_64 AppImage"));
            return;
        }
        const QJsonObject a = assets.value(pick);
        m_expectedSize = a.value(QLatin1String("size")).toVariant().toLongLong();
        const QString digest = a.value(QLatin1String("digest")).toString();
        m_expectedSha256 = digest.startsWith(QLatin1String("sha256:")) ? digest.mid(7).toLower() : QString();
        downloadAsset(pick, a.value(QLatin1String("browser_download_url")).toString());
    });
}

void HubInstallJob::downloadAsset(const QString &name, const QString &urlText)
{
    const QUrl url(urlText);
    if (!allowed(url) || name != QFileInfo(name).fileName() || name.startsWith(QLatin1Char('.'))) {
        fail(tr("Refusing to download from this address"));
        return;
    }
    QDir().mkpath(m_paths.updateDir());
    m_file = new QFile(m_paths.updateDir() + QLatin1Char('/') + name + QStringLiteral(".part"), this);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("Could not write to %1").arg(m_paths.updateDir()));
        return;
    }
    log(tr("downloading %1").arg(name));
    m_reply = m_net.get(request(url));
    connect(m_reply, &QNetworkReply::readyRead, this, [this] { writeChunk(); });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        if (total > 0) {
            reportProgress(int(got * 100 / total));
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, name] {
        writeChunk();
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        const bool flushed = m_file->flush();
        m_file->close();
        const QString part = m_file->fileName();
        const bool ok = r->error() == QNetworkReply::NoError;
        const QString err = r->errorString();
        r->deleteLater();
        if (m_cancelled || m_writeFailed || !flushed || !ok) {
            QFile::remove(part);
            if (m_cancelled) {
                finish({false, tr("Cancelled")});
            } else {
                fail(m_writeFailed || !flushed ? tr("The download could not be saved in %1").arg(m_paths.updateDir())
                                               : tr("The download failed: %1").arg(err));
            }
            return;
        }
        UpdateCheck expected;
        expected.size = m_expectedSize;
        expected.sha256 = m_expectedSha256;
        const QString mismatch = verifyDownload(part, expected);
        if (!mismatch.isEmpty()) {
            QFile::remove(part);
            fail(mismatch);
            return;
        }
        if (!m_expectedSha256.isEmpty()) {
            log(tr("The download matches the SHA-256 checksum the release publishes."));
        }
        // Give it its real name, check it is an AppImage at all, and only then let it into the library.
        const QString staged = m_paths.updateDir() + QLatin1Char('/') + name;
        QFile::remove(staged);
        QFile::rename(part, staged);
        if (!m_manager.isAppImage(staged)) {
            QFile::remove(staged);
            fail(tr("What was downloaded is not an AppImage; nothing was added to your library"));
            return;
        }
        QFile f(staged);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (f.open(QIODevice::ReadOnly)) {
            hash.addData(&f);
        }
        log(tr("SHA-256 %1. Compare it with what the publisher lists before trusting this file.")
                .arg(QString::fromLatin1(hash.result().toHex())));
        const ImportResult imp = m_manager.importFile(staged, true);
        if (imp.status == ImportResult::Failed) {
            QFile::remove(staged);
            fail(imp.error);
            return;
        }
        QString summary = imp.status == ImportResult::AlreadyInLibrary
                              ? tr("An identical copy was already in your library")
                              : tr("Added %1 to your AppImage library").arg(m_display);
        if (imp.status == ImportResult::AlreadyInLibrary) {
            QFile::remove(staged);
        }
        if (m_addToMenu) {
            const OpResult menu = m_manager.addToMenu(imp.path);
            summary +=
                menu.ok ? tr(" and the application menu") : tr(" (could not add it to the menu: %1)").arg(menu.message);
        }
        log(summary);
        finish({true, summary});
    });
}

void HubInstallJob::writeChunk()
{
    if (!m_reply) {
        return;
    }
    const QByteArray chunk = m_reply->readAll();
    if (!m_writeFailed && m_file->write(chunk) != chunk.size()) {
        m_writeFailed = true; // disk full, say: the finished handler throws the partial file away
        m_reply->abort();
    }
}

void HubInstallJob::cancel()
{
    Job::cancel();
    m_cancelled = true;
    if (m_reply) {
        m_reply->abort();
    }
}
} // namespace Wrangler

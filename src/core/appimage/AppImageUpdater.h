// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImageManager.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>

class QNetworkReply;
class QFile;

namespace Wrangler
{
// Parsed AppImage update information (the `.upd_info` string).
struct UpdateInfo {
    enum Kind { None, GitHubReleases, Zsync };
    Kind kind = None;
    QString user, repo, tag; // GitHubReleases
    QString assetGlob;       // GitHubReleases: which release asset is this app
    QString zsyncUrl;        // Zsync
    QString raw;
};
UpdateInfo parseUpdateInfo(const QString &raw);

struct UpdateCheck {
    bool ok = false; // the check itself worked
    bool available = false;
    QString error;
    QString latestName; // release asset / file name
    QString downloadUrl;
    qint64 size = 0; // expected size of the download; 0 when unknown
    QString sha256;  // expected hex digest, from the release (GitHub's asset "digest"), if it gives one
    QString sha1;    // expected hex digest, from the .zsync control file, if there is one
    QString tag;
    QString note; // how "available" was decided
};

// The header of a .zsync control file: what the full file must look like.
struct ZsyncHeader {
    bool ok = false;
    QString fileName, url, sha1;
    qint64 length = -1;
};
ZsyncHeader parseZsyncHeader(const QByteArray &data);

// Checks a finished download against what the release said it would be. Empty when it matches.
QString verifyDownload(const QString &file, const UpdateCheck &expected);

// Checks and downloads updates over HTTPS. It only ever talks to the network when asked to.
// The built-in checker understands GitHub releases and plain zsync URLs; appimageupdatetool is not required.
class AppImageUpdater : public QObject
{
    Q_OBJECT
  public:
    explicit AppImageUpdater(const AppImageManager &manager, QObject *parent = nullptr);

    void setApiBase(const QString &base) { m_apiBase = base; } // tests point this at a local server

    void check(const QString &path);
    void update(const QString &path, const UpdateCheck &check);
    bool busy() const { return !m_active.isEmpty(); }

  Q_SIGNALS:
    void checked(const QString &path, const Wrangler::UpdateCheck &result);
    void progress(const QString &path, qint64 received, qint64 total);
    void updated(const QString &path, const Wrangler::OpResult &result);

  private:
    struct Download {
        QString path;
        UpdateCheck check;
        QFile *file = nullptr;
        QNetworkReply *reply = nullptr;
        bool writeFailed = false;
    };
    void finishCheckGitHub(const QString &path, const UpdateInfo &info, QNetworkReply *reply);
    void finishCheckZsync(const QString &path, QNetworkReply *reply, const QString &imageUrl,
                          const ZsyncHeader &header);
    void checkZsyncImage(const QString &path, const QString &imageUrl, const ZsyncHeader &header);
    void emitFailure(const QString &path, const QString &error);

    AppImageManager m_manager;
    QNetworkAccessManager m_net;
    QString m_apiBase = QStringLiteral("https://api.github.com");
    QHash<QString, Download *> m_active;
};
} // namespace Wrangler
Q_DECLARE_METATYPE(Wrangler::UpdateCheck)
Q_DECLARE_METATYPE(Wrangler::OpResult)

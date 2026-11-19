// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImageManager.h"
#include "jobs/Job.h"

#include <QNetworkAccessManager>

class QNetworkReply;
class QFile;

namespace Wrangler
{
// Downloads an AppImage from the latest GitHub release of a community-catalogue entry and imports it into the library.
// The catalogue is unverified, so the job says so, records the SHA-256 and never runs the file.
class HubInstallJob : public Job
{
    Q_OBJECT
  public:
    // `repo` is "owner/repo".
    HubInstallJob(const AppImagePaths &paths, const QString &repo, const QString &displayName, bool addToMenu,
                  QObject *parent = nullptr);
    void setApiBase(const QString &base) { m_apiBase = base; } // tests use a local server
    // A job for an app whose publisher serves one fixed AppImage address (CurseForge): no GitHub lookup, and no
    // "unverified catalogue" warning. `fileName` is what it is called in the library.
    static HubInstallJob *official(const AppImagePaths &paths, const QString &url, const QString &fileName,
                                   const QString &displayName, bool addToMenu, QObject *parent = nullptr);

    void start() override;
    void cancel() override;

    // The release asset that is "the" x86_64 AppImage, or empty.
    static QString pickAsset(const QStringList &names);

  private:
    void downloadAsset(const QString &name, const QString &url);
    void fail(const QString &why);
    void writeChunk();

    AppImagePaths m_paths;
    AppImageManager m_manager;
    QString m_repo, m_display, m_apiBase = QStringLiteral("https://api.github.com");
    QString m_directUrl, m_directName; // official(): the fixed download
    bool m_addToMenu;
    QNetworkAccessManager m_net;
    QNetworkReply *m_reply = nullptr;
    QFile *m_file = nullptr;
    bool m_cancelled = false;
    bool m_writeFailed = false;
    qint64 m_expectedSize = 0; // from the release; 0 when it does not say
    QString m_expectedSha256;  // from the release's asset "digest", when GitHub provides one
};
} // namespace Wrangler

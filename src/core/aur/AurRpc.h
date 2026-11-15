// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace Wrangler
{
struct AurPackage {
    QString name;
    QString packageBase;
    QString version;
    QString description;
    QString maintainer; // empty: the package is orphaned
    QString url;        // upstream project
    int votes = 0;
    double popularity = 0;
    QDateTime firstSubmitted;
    QDateTime lastModified;
    QDateTime outOfDate;                                        // invalid when not flagged
    QStringList depends, makeDepends, checkDepends, optDepends; // only in `info` answers

    bool orphaned() const { return maintainer.isEmpty(); }
    bool flaggedOutOfDate() const { return outOfDate.isValid(); }
    QString pageUrl() const { return QStringLiteral("https://aur.archlinux.org/packages/") + name; }
};

// The AUR RPC interface (v5): https://aur.archlinux.org/rpc/v5/... Only package names, descriptions and versions
// leave this machine, and only when the user has switched the AUR on.
QList<AurPackage> parseAurRpc(const QByteArray &json, QString *error = nullptr);

// Blocking calls (own event loop; call from a worker thread). `base` is overridable for tests.
QList<AurPackage> aurSearchBlocking(const QString &text, QString *error = nullptr,
                                    const QString &base = QStringLiteral("https://aur.archlinux.org"));
// At most 150 names per request, as the AUR allows.
QList<AurPackage> aurInfoBlocking(const QStringList &names, QString *error = nullptr,
                                  const QString &base = QStringLiteral("https://aur.archlinux.org"));
// Plain-text fetch for a PKGBUILD or .SRCINFO from the AUR's git web interface.
QByteArray aurFetchFileBlocking(const QString &packageBase, const QString &file, QString *error = nullptr,
                                const QString &base = QStringLiteral("https://aur.archlinux.org"));
} // namespace Wrangler

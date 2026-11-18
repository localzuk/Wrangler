// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/appimage/AppImageBackend.h"

#include "appimage/AppImageInfo.h"
#include "categorise/DesktopFile.h"
#include "model/IconSource.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtConcurrent>

namespace Wrangler
{
namespace
{
QString sha256Of(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

QString guessNameFromFile(const QString &file)
{
    QString n = QFileInfo(file).completeBaseName();
    static const QRegularExpression tail(QStringLiteral("[-_.](x86_64|x64|amd64|linux|latest|\\d.*)$"),
                                         QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < 4; ++i) {
        const QString t = QString(n).remove(tail);
        if (t == n || t.isEmpty()) {
            break;
        }
        n = t;
    }
    return n;
}
} // namespace

AppImageBackend::AppImageBackend(const QStringList &folders, const QString &cacheFile, QObject *parent)
    : Backend(parent), m_folders(folders), m_cacheFile(cacheFile)
{
}

QStringList AppImageBackend::defaultFolders()
{
    const QString home = QDir::homePath();
    return {home + QStringLiteral("/Applications"), home + QStringLiteral("/Downloads")};
}

QString AppImageBackend::defaultCacheFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
           QStringLiteral("/wrangler/appimage.json");
}

qint64 AppImageBackend::squashfsOffset(const QString &path)
{
    return Wrangler::squashfsOffset(path);
}

Inventory AppImageBackend::readInventory() const
{
    Inventory inv;

    QJsonObject cache;
    {
        QFile cf(m_cacheFile);
        if (!m_cacheFile.isEmpty() && cf.open(QIODevice::ReadOnly)) {
            cache = QJsonDocument::fromJson(cf.readAll()).object();
        }
    }
    QJsonObject newCache;

    QStringList found;
    for (qsizetype i = 0; i < m_folders.size(); ++i) {
        const QDir dir(m_folders.at(i));
        const auto isImage = [](const QFileInfo &fi) {
            return fi.isFile() && fi.fileName().endsWith(QLatin1String(".appimage"), Qt::CaseInsensitive);
        };
        const QFileInfoList top = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &fi : top) {
            if (isImage(fi)) {
                found << fi.absoluteFilePath();
            } else if (fi.isDir() && i == 0) { // the library may use one level of subfolders
                const QFileInfoList sub = QDir(fi.absoluteFilePath()).entryInfoList(QDir::Files);
                for (const QFileInfo &s : sub) {
                    if (isImage(s)) {
                        found << s.absoluteFilePath();
                    }
                }
            }
        }
    }

    for (const QString &file : std::as_const(found)) {
        const QFileInfo fi(file);
        const QString key = fi.canonicalFilePath();
        const QString stamp = QStringLiteral("%1|%2").arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch());
        QJsonObject meta = cache.value(key).toObject();
        const QString cachedIcon = meta.value(QLatin1String("iconFile")).toString();
        const bool iconMissing =
            !meta.contains(QLatin1String("iconChecked")) || (!cachedIcon.isEmpty() && !QFileInfo::exists(cachedIcon));
        if (meta.value(QLatin1String("stamp")).toString() != stamp || iconMissing) {
            meta = {};
            meta[QLatin1String("stamp")] = stamp;
            meta[QLatin1String("sha256")] = sha256Of(file);
            const AppImageInfo info = readAppImageInfo(file, !m_cacheFile.isEmpty());
            const DesktopInfo &d = info.desktop;
            // The icon is kept next to the scan cache, named by content, so it survives moves and renames.
            meta[QLatin1String("iconChecked")] = true;
            if (!info.iconData.isEmpty() && !m_cacheFile.isEmpty()) {
                const QString dir = QFileInfo(m_cacheFile).absolutePath() + QStringLiteral("/appimage-icons");
                QDir().mkpath(dir);
                const QString iconPath = dir + QLatin1Char('/') + meta.value(QLatin1String("sha256")).toString() +
                                         QLatin1Char('.') + info.iconSuffix;
                QFile out(iconPath);
                if (out.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                    out.write(info.iconData) == info.iconData.size()) {
                    meta[QLatin1String("iconFile")] = iconPath;
                }
            }
            meta[QLatin1String("name")] = d.name;
            meta[QLatin1String("summary")] = d.comment;
            meta[QLatin1String("version")] = d.appImageVersion;
            meta[QLatin1String("categories")] = QJsonArray::fromStringList(d.categories);
            meta[QLatin1String("terminal")] = d.terminal;
            meta[QLatin1String("hasDesktop")] = d.valid;
        }
        newCache[key] = meta;

        Item item;
        item.ref = {Source::AppImage, key};
        item.name = meta.value(QLatin1String("name")).toString();
        if (item.name.isEmpty()) {
            item.name = guessNameFromFile(file);
        }
        item.version = meta.value(QLatin1String("version")).toString();
        item.summary = meta.value(QLatin1String("summary")).toString();
        item.installedSize = fi.size();
        item.kind = Kind::Application;
        item.explicitlyInstalled = true;
        item.origin = fi.absolutePath();
        item.path = key;
        item.sha256 = meta.value(QLatin1String("sha256")).toString();
        item.confinement = QStringLiteral("none");
        item.icon = IconSource::fileUrl(meta.value(QLatin1String("iconFile")).toString());
        item.hasDesktopEntry = meta.value(QLatin1String("hasDesktop")).toBool();
        item.terminalApp = meta.value(QLatin1String("terminal")).toBool();
        for (const QJsonValue &c : meta.value(QLatin1String("categories")).toArray()) {
            item.desktopCategories << c.toString();
        }
        inv.items.append(item);
    }

    if (!m_cacheFile.isEmpty()) {
        QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
        QFile cf(m_cacheFile);
        if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            cf.write(QJsonDocument(newCache).toJson(QJsonDocument::Compact));
        }
    }

    // Duplicates: same SHA-256, or same embedded identity (name + version). The copy in the library
    // (first folder) is kept; everything else is flagged. Without a library copy, the first one wins.
    const QString library = m_folders.isEmpty() ? QString() : QDir(m_folders.first()).absolutePath();
    QHash<QString, QList<int>> groups;
    for (int i = 0; i < inv.items.size(); ++i) {
        const Item &it = inv.items.at(i);
        groups[QStringLiteral("sha:") + it.sha256] << i;
        if (it.hasDesktopEntry) { // embedded identity is only trustworthy when we read it from the image
            groups[QStringLiteral("name:") + it.name.toLower()] << i;
        }
    }
    for (const QList<int> &g : std::as_const(groups)) {
        if (g.size() < 2) {
            continue;
        }
        int keep = g.first();
        for (int i : g) {
            if (inv.items.at(i).origin.startsWith(library)) {
                keep = i;
                break;
            }
        }
        for (int i : g) {
            if (i == keep || inv.items.at(i).duplicate) {
                continue;
            }
            Item &dup = inv.items[i];
            const Item &kept = inv.items.at(keep);
            dup.duplicate = true;
            dup.duplicateNote = dup.sha256 == kept.sha256
                                    ? QStringLiteral("Identical copy of %1. Delete this copy to clear the warning.").arg(kept.path)
                                    : QStringLiteral("Same app as %1 (different build). Keep one and remove the other.").arg(kept.path);
        }
    }
    return inv;
}

QFuture<Inventory> AppImageBackend::loadInstalled()
{
    return m_work.track(QtConcurrent::run([this] { return readInventory(); }));
}

QFuture<QList<CatalogEntry>> AppImageBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> AppImageBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> AppImageBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> AppImageBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *AppImageBackend::execute(const InstallPlan &)
{
    return nullptr;
}

QStringList AppImageBackend::files(const Item &item) const
{
    return {item.path};
}
} // namespace Wrangler

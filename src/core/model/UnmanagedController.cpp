// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/UnmanagedController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QUrl>

namespace Wrangler
{
UnmanagedController::UnmanagedController(ItemListModel *inventory, JobQueue *queue, const Executors &executors,
                                         const UnmanagedRoots &roots, QObject *parent)
    : QObject(parent), m_inventory(inventory), m_queue(queue), m_exec(executors), m_roots(roots)
{
}

QVariantMap UnmanagedController::preview(const QString &refKey) const
{
    QVariantMap out{
        {QStringLiteral("ok"), false}, {QStringLiteral("blocked"), false}, {QStringLiteral("danger"), true}};
    const ItemRef ref = m_inventory->itemRef(refKey);
    if (ref.source != Source::Unmanaged || !isUnmanagedPlace(m_roots, ref.id)) {
        out[QStringLiteral("body")] = tr("This is not something that was installed by hand.");
        return out;
    }
    const QString path = ref.id;
    const QFileInfo fi(path);
    if (!fi.isSymLink() && !fi.exists()) {
        out[QStringLiteral("body")] = tr("It is already gone.");
        return out;
    }
    const QVariantMap d = m_inventory->details(refKey);
    const QString name = d.value(QStringLiteral("name")).toString();
    const QString size = QLocale().formattedDataSize(d.value(QStringLiteral("installedSize")).toLongLong());
    // Asked again now: a launcher may have been added or removed since the list was made.
    const QStringList launchers = launchersInto(m_roots, path);
    QStringList paths{path};
    paths += launchers;
    const bool dir = fi.isDir() && !fi.isSymLink();
    QString body = dir ? tr("Deletes the folder %1 and everything in it (%2).").arg(path, size)
                       : tr("Deletes the file %1.").arg(path);
    if (!launchers.isEmpty()) {
        body += QLatin1Char(' ') +
                tr("Also deletes the launcher(s) that start it: %1.").arg(launchers.join(QStringLiteral(", ")));
    }
    body += QLatin1Char(' ') +
            tr("No package manager knows about it, so nothing can bring it back, and settings it kept in "
               "your home folder stay where they are.");
    QStringList commands;
    for (const QString &p : paths) {
        commands << QStringLiteral("rm -rf -- %1").arg(p);
    }
    out[QStringLiteral("ok")] = true;
    out[QStringLiteral("title")] = tr("Delete %1?").arg(name);
    out[QStringLiteral("name")] = name;
    out[QStringLiteral("body")] = body;
    out[QStringLiteral("paths")] = paths;
    out[QStringLiteral("command")] = commands.join(QStringLiteral("\n"));
    out[QStringLiteral("size")] = d.value(QStringLiteral("installedSize"));
    QString uninstaller;
    if (dir) {
        for (const QFileInfo &f : QDir(path).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
            if (f.fileName().startsWith(QLatin1String("uninstall"), Qt::CaseInsensitive) && f.isExecutable()) {
                uninstaller = f.absoluteFilePath();
                break;
            }
        }
    }
    out[QStringLiteral("uninstaller")] = uninstaller;
    return out;
}

int UnmanagedController::remove(const QString &refKey)
{
    const QVariantMap pv = preview(refKey);
    if (!pv.value(QStringLiteral("ok")).toBool()) {
        Q_EMIT notice(pv.value(QStringLiteral("body")).toString());
        return 0;
    }
    const QStringList paths = pv.value(QStringLiteral("paths")).toStringList();
    const Executors ex = m_exec;
    return m_queue->enqueue(
        tr("Delete %1").arg(pv.value(QStringLiteral("name")).toString()), Source::Unmanaged,
        [ex, paths] { return ex.removeUnmanaged(paths); },
        pv.value(QStringLiteral("command")).toString().split(QLatin1Char('\n')));
}

void UnmanagedController::showFolder(const QString &path) const
{
    const QFileInfo fi(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.isDir() ? path : fi.absolutePath()));
}
} // namespace Wrangler

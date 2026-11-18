// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "unmanaged/UnmanagedScanner.h"

#include "games/GameScanner.h" // directorySize
#include "helper/AlpmOps.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace Wrangler
{
namespace
{
const QStringList &standardFolders()
{
    static const QStringList s{QStringLiteral("bin"),   QStringLiteral("sbin"),    QStringLiteral("etc"),
                               QStringLiteral("games"), QStringLiteral("include"), QStringLiteral("lib"),
                               QStringLiteral("lib64"), QStringLiteral("libexec"), QStringLiteral("man"),
                               QStringLiteral("share"), QStringLiteral("src")};
    return s;
}

// Package files are listed as "opt/foo/bar" and "usr/local/bin/x": every owned path, and every folder above one.
QSet<QString> ownedPlusAncestors(const QString &dbPath)
{
    QSet<QString> out;
    for (const QString &p : Alpm::ownedPaths(dbPath, {QStringLiteral("opt/"), QStringLiteral("usr/local/")})) {
        QString cur = p;
        while (cur.size() > 1 && !out.contains(cur)) {
            out.insert(cur);
            cur.truncate(cur.lastIndexOf(QLatin1Char('/')));
        }
    }
    return out;
}

QDir::Filters all()
{
    return QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;
}

bool underOrEqual(const QString &path, const QString &folder)
{
    return path == folder || path.startsWith(folder + QLatin1Char('/'));
}

QString findUninstaller(const QString &dir)
{
    for (const QFileInfo &f : QDir(dir).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (f.fileName().startsWith(QLatin1String("uninstall"), Qt::CaseInsensitive) && f.isExecutable()) {
            return f.absoluteFilePath();
        }
    }
    return {};
}

UnmanagedEntry make(const QFileInfo &fi, const QString &place, bool measure)
{
    UnmanagedEntry e;
    e.path = fi.absoluteFilePath();
    e.name = fi.fileName();
    e.place = place;
    e.isDir = fi.isDir() && !fi.isSymLink();
    e.modified = fi.lastModified().toSecsSinceEpoch();
    if (e.isDir) {
        e.empty = QDir(e.path).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        e.size = measure ? qMax<qint64>(0, directorySize(e.path)) : 0;
        e.uninstaller = findUninstaller(e.path);
    } else {
        e.size = fi.isSymLink() ? 0 : fi.size();
    }
    return e;
}
} // namespace

bool isUnmanagedPlace(const UnmanagedRoots &roots, const QString &path)
{
    const QString p = QDir::cleanPath(path);
    if (p != path) {
        return false;
    }
    auto relative = [&](const QString &root) -> QString {
        const QString r = QDir::cleanPath(root);
        return p.startsWith(r + QLatin1Char('/')) ? p.mid(r.size() + 1) : QString();
    };
    const QString inOpt = relative(roots.opt);
    if (!inOpt.isEmpty()) {
        return !inOpt.contains(QLatin1Char('/')); // /opt/<thing> and nothing deeper
    }
    const QString inLocal = relative(roots.local);
    if (inLocal.isEmpty()) {
        return false;
    }
    const QStringList parts = inLocal.split(QLatin1Char('/'));
    if (standardFolders().contains(parts.first())) {
        return parts.size() == 2 && parts.first() != QLatin1String("man"); // bin/foo, share/foo
    }
    return parts.size() == 1; // /usr/local/foo
}

QStringList launchersInto(const UnmanagedRoots &roots, const QString &path)
{
    QStringList out;
    for (const char *sub : {"bin", "sbin"}) {
        const QDir dir(roots.local + QLatin1Char('/') + QLatin1String(sub));
        for (const QFileInfo &f : dir.entryInfoList(all())) {
            if (!f.isSymLink()) {
                continue;
            }
            const QString target = f.symLinkTarget();
            // A link is written with the system's names (/usr/local/...), a test's with its own; either is the same
            // place.
            if (underOrEqual(target, path) ||
                (path.startsWith(roots.local + QLatin1Char('/')) &&
                 underOrEqual(target, QStringLiteral("/usr/local") + path.mid(roots.local.size()))) ||
                (path.startsWith(roots.opt + QLatin1Char('/')) &&
                 underOrEqual(target, QStringLiteral("/opt") + path.mid(roots.opt.size())))) {
                out << f.absoluteFilePath();
            }
        }
    }
    out.sort();
    return out;
}

QList<UnmanagedEntry> scanUnmanaged(const UnmanagedRoots &roots)
{
    const QSet<QString> owned = ownedPlusAncestors(roots.pacmanDb);
    auto isOwned = [&](const QString &logical) { return owned.contains(logical); };
    QList<UnmanagedEntry> out;

    // /opt: each thing directly inside it that no package put there.
    for (const QFileInfo &f : QDir(roots.opt).entryInfoList(all())) {
        if (!isOwned(QStringLiteral("/opt/") + f.fileName())) {
            out.append(make(f, QStringLiteral("/opt"), true));
        }
    }

    // /usr/local: its own folders for programs, then the loose files in the standard ones.
    QList<QFileInfo> loose;
    for (const QFileInfo &f : QDir(roots.local).entryInfoList(all())) {
        if (standardFolders().contains(f.fileName())) {
            continue;
        }
        if (!isOwned(QStringLiteral("/usr/local/") + f.fileName())) {
            out.append(make(f, QStringLiteral("/usr/local"), true));
        }
    }
    for (const QString &sub : standardFolders()) {
        if (sub == QLatin1String("man")) {
            continue; // manual pages are not software of their own
        }
        const QString place = QStringLiteral("/usr/local/") + sub;
        const bool binary = sub == QLatin1String("bin") || sub == QLatin1String("sbin");
        for (const QFileInfo &f : QDir(roots.local + QLatin1Char('/') + sub).entryInfoList(all())) {
            if (isOwned(place + QLatin1Char('/') + f.fileName())) {
                continue;
            }
            if (f.isSymLink() && f.symLinkTarget().contains(QLatin1String("/man"))) {
                continue; // share/man -> ../man
            }
            if (!binary && f.isDir() && !f.isSymLink() &&
                QDir(f.absoluteFilePath()).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
                continue; // empty shell folders are the system's, not leftovers worth listing
            }
            loose.append(f);
            UnmanagedEntry e = make(f, place, true);
            e.kind = binary ? UnmanagedEntry::Tool : UnmanagedEntry::Other;
            out.append(e);
        }
    }

    // A launcher in bin that points into a program's folder belongs to that program, not a thing of its own.
    QList<UnmanagedEntry> result;
    QSet<QString> claimed;
    for (UnmanagedEntry &e : out) {
        if (e.isDir) {
            e.launchers = launchersInto(roots, e.path);
            for (const QString &l : std::as_const(e.launchers)) {
                claimed.insert(l);
            }
        }
    }
    for (const UnmanagedEntry &e : std::as_const(out)) {
        if (!claimed.contains(e.path)) {
            result.append(e);
        }
    }
    return result;
}
} // namespace Wrangler

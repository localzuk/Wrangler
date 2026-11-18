// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace Wrangler
{
// Where hand-installed software lives. The defaults are the real folders; tests point them at scratch ones.
struct UnmanagedRoots {
    QString opt = QStringLiteral("/opt");
    QString local = QStringLiteral("/usr/local");
    QString pacmanDb = QStringLiteral("/var/lib/pacman");
    static UnmanagedRoots system() { return {}; }
};

// One thing somebody put in /opt or /usr/local without a package manager: a folder, a script, a program.
struct UnmanagedEntry {
    enum Kind { Folder, Tool, Other };
    QString path;  // where it really is
    QString name;  // its file or folder name
    QString place; // the folder it sits in, as the system names it: "/opt", "/usr/local/bin"
    Kind kind = Folder;
    bool isDir = false;
    bool empty = false;    // a folder with nothing in it: a leftover
    qint64 size = 0;       // bytes, everything inside for a folder
    qint64 modified = 0;   // seconds since the epoch
    QStringList launchers; // links in /usr/local/bin or sbin that start it
    QString uninstaller;   // a program in it called uninstall..., if it brought one
};

// Everything in /opt and /usr/local that no installed package owns. Measures folders, so run it off the main thread.
QList<UnmanagedEntry> scanUnmanaged(const UnmanagedRoots &roots = UnmanagedRoots::system());

// The links in bin/sbin under /usr/local that point into `path`, looked up now.
QStringList launchersInto(const UnmanagedRoots &roots, const QString &path);

// True when `path` is somewhere Wrangler is allowed to treat as hand-installed: a direct child of /opt, or something at
// most two levels below /usr/local (never /usr/local/bin itself, or /opt itself).
bool isUnmanagedPlace(const UnmanagedRoots &roots, const QString &path);
} // namespace Wrangler

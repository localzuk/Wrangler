// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace Wrangler
{
// What the review screen is built from. A PKGBUILD is a shell script that runs as you when the package is built, and
// install scripts run as root: reading the recipe is the safety model for the AUR, not an extra.
struct SrcInfo {
    QString pkgbase, pkgname, pkgver, pkgrel;
    QStringList depends, makeDepends, checkDepends, optDepends;
    QStringList sources, checksums;
    QStringList provides, conflicts;
    QString installFile; // the .install script, if any
};
SrcInfo parseSrcInfo(const QString &text);
// "foo>=1.2: why" / "foo>=1.2" -> "foo"
QString dependencyName(const QString &dep);

struct Finding {
    enum Severity { Note, Warning, Danger };
    Severity severity = Note;
    int line = 0; // 1-based; 0 when it concerns the whole file
    QString message;
    QString excerpt;
};
// Heuristics, not a verdict: they point the reader at the lines worth reading first. Most-severe first.
QList<Finding> scanPkgbuild(const QString &pkgbuild, const SrcInfo &info = {});
QList<Finding> scanInstallScript(const QString &script);

// .SRCINFO is written by the uploader and is not checked against the PKGBUILD, so the review does not rely on it
// alone. The install scripts the PKGBUILD itself names (install=..., with $pkgname/$pkgbase filled in from info);
// a name that still holds a shell expansion is returned as it is, so the caller can flag it.
QStringList pkgbuildInstallFiles(const QString &pkgbuild, const SrcInfo &info);
// Sources that are files in the package's own git repository (patches, scripts, units), not downloads.
QStringList localSourceFiles(const SrcInfo &info);
// A plain file name at the top of the package repository: nothing that could point elsewhere.
bool safeRepoFileName(const QString &name);

// Unified-style line diff ("+", "-", " " prefixes, 3 lines of context) between the last recipe the user approved and
// this one. Empty when they are identical.
QString diffText(const QString &before, const QString &after);

// Remembers the recipe the user last approved for each package, so an update can show what changed.
class ReviewStore
{
  public:
    explicit ReviewStore(const QString &dir) : m_dir(dir) {}
    QMap<QString, QString> load(const QString &package) const; // file name -> content, empty if never reviewed
    bool save(const QString &package, const QMap<QString, QString> &files) const;
    static bool validName(const QString &package);

  private:
    QString m_dir;
};
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SettingsFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace Wrangler::SettingsFile
{
namespace
{
// Every group Wrangler writes. Anything else in the old file belongs to KDE Frameworks and stays there.
bool wranglerGroup(QByteArrayView name)
{
    static const QByteArrayView groups[] = {"AppImage",  "AppImageLibrary", "CatalogMatch",
                                            "Overrides", "Preferences",     "PreferencesByCategory"};
    for (const QByteArrayView g : groups) {
        if (name == g) {
            return true;
        }
    }
    return false;
}
} // namespace

QString defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           QStringLiteral("/wrangler/settings.ini");
}

QString legacyPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/wranglerrc");
}

Migration migrate(const QString &legacy, const QString &target)
{
    if (QFileInfo::exists(target) || !QFileInfo::exists(legacy)) {
        return Migration::NotNeeded;
    }
    QFile in(legacy);
    if (!in.open(QIODevice::ReadOnly)) {
        return Migration::Failed;
    }
    const QByteArray original = in.readAll();
    in.close();

    // Copy first, whole: QSettings ignores the groups that are not its own.
    if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
        return Migration::Failed;
    }
    QSaveFile out(target);
    if (!out.open(QIODevice::WriteOnly) || out.write(original) != original.size() || !out.commit()) {
        return Migration::Failed;
    }

    // Then take Wrangler's sections out of the old file, line by line, so KConfig's own entries are left as they were.
    QByteArray rest;
    bool ours = false;
    for (const QByteArray &line : original.split('\n')) {
        const QByteArray t = line.trimmed();
        if (t.startsWith('[') && t.endsWith(']')) {
            ours = wranglerGroup(QByteArrayView(t).sliced(1, t.size() - 2));
        }
        if (!ours) {
            rest += line + '\n';
        }
    }
    if (rest.trimmed().isEmpty()) {
        QFile::remove(legacy); // a leftover copy only means a few warnings, so its failure is not the move's
        return Migration::Moved;
    }
    QSaveFile left(legacy);
    if (left.open(QIODevice::WriteOnly)) {
        left.write(rest.trimmed() + '\n');
        left.commit();
    }
    return Migration::Moved;
}
} // namespace Wrangler::SettingsFile

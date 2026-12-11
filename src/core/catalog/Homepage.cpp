// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/Homepage.h"

#include <QRegularExpression>
#include <QSet>

namespace Wrangler
{
QString normalisedHomepage(QString url)
{
    url = url.trimmed().toLower();
    for (const char *prefix : {"https://", "http://"}) {
        if (url.startsWith(QLatin1String(prefix))) {
            url.remove(0, int(qstrlen(prefix)));
        }
    }
    if (url.startsWith(QLatin1String("www."))) {
        url.remove(0, 4);
    }
    const qsizetype cut = url.indexOf(QRegularExpression(QStringLiteral("[?#]")));
    if (cut >= 0) {
        url.truncate(cut);
    }
    while (url.endsWith(QLatin1Char('/'))) {
        url.chop(1);
    }
    return url;
}

bool sameHomepage(const QString &a, const QString &b)
{
    const QString x = normalisedHomepage(a);
    if (x.isEmpty() || x != normalisedHomepage(b)) {
        return false;
    }
    // Sites that host many projects, or are the umbrella of many apps: only a page of their own tells.
    static const QSet<QString> shared{
        QStringLiteral("github.com"),        QStringLiteral("gitlab.com"),       QStringLiteral("codeberg.org"),
        QStringLiteral("bitbucket.org"),     QStringLiteral("sourceforge.net"),  QStringLiteral("sr.ht"),
        QStringLiteral("launchpad.net"),     QStringLiteral("gitlab.gnome.org"), QStringLiteral("invent.kde.org"),
        QStringLiteral("kde.org"),           QStringLiteral("apps.kde.org"),     QStringLiteral("gnome.org"),
        QStringLiteral("apps.gnome.org"),    QStringLiteral("wiki.gnome.org"),   QStringLiteral("freedesktop.org"),
        QStringLiteral("flathub.org"),       QStringLiteral("snapcraft.io"),     QStringLiteral("archlinux.org"),
        QStringLiteral("aur.archlinux.org"), QStringLiteral("pypi.org"),         QStringLiteral("npmjs.com"),
        QStringLiteral("crates.io"),         QStringLiteral("appimagehub.com"),
    };
    return !shared.contains(x);
}
} // namespace Wrangler

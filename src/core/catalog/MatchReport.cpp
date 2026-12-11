// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/MatchReport.h"

#include "catalog/Matcher.h"

namespace Wrangler
{
namespace
{
// Reports are read by the project, so they are in English whatever language the app is in.
const char *sourceLabel(Source s)
{
    switch (s) {
    case Source::Native:
        return "pacman";
    case Source::Aur:
        return "AUR";
    case Source::Flatpak:
        return "Flatpak";
    case Source::Snap:
        return "Snap";
    case Source::AppImage:
        return "AppImage";
    case Source::Game:
        return "Steam";
    case Source::Container:
        return "Container";
    case Source::Unmanaged:
        return "Unmanaged";
    }
    return "";
}

QString cell(QString s)
{
    s.replace(QLatin1Char('|'), QLatin1String("\\|"));
    s.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return s.isEmpty() ? QStringLiteral("–") : s;
}

QString cleanId(QString id)
{
    if (id.endsWith(QLatin1String(".desktop"))) {
        id.chop(8);
    }
    return id;
}

// A YAML scalar for the curated lists: a selector has a colon in it, so it is quoted.
QString yamlScalar(const QString &s)
{
    return s.contains(QLatin1Char(':')) ? QLatin1Char('"') + s + QLatin1Char('"') : s;
}

QString label(const CatalogEntry &e)
{
    return e.name + QLatin1String(" (") + QLatin1String(sourceLabel(e.ref.source)) + QLatin1Char(')');
}

constexpr int MaxRows = 8; // a card rarely has more; the link has to stay short enough for a browser
} // namespace

QString matchReportSuggestion(MatchReportKind kind, const QList<CatalogEntry> &first, const QList<CatalogEntry> &second)
{
    if (first.isEmpty() || second.isEmpty()) {
        return {};
    }
    if (kind == MatchReportKind::NotSame) {
        // Entries rather than ids: a reused or wrong id is often why they were put together.
        return QStringLiteral("# data/app-apart.yaml\n- [%1, %2]")
            .arg(entrySelector(first.first()), entrySelector(second.first()));
    }
    // The same app: point one side's id (or, with none, the entry itself) at the other's. Flathub's reverse-DNS id is
    // upstream's own, so it is the one kept when either side has it.
    auto flatpakId = [](const QList<CatalogEntry> &side) {
        for (const CatalogEntry &e : side) {
            if (e.ref.source == Source::Flatpak && !e.appstreamId.isEmpty()) {
                return cleanId(e.appstreamId);
            }
        }
        return QString();
    };
    auto anyId = [](const QList<CatalogEntry> &side) {
        for (const CatalogEntry &e : side) {
            if (!e.appstreamId.isEmpty()) {
                return cleanId(e.appstreamId);
            }
        }
        return QString();
    };
    const bool keepFirst = !flatpakId(first).isEmpty() && flatpakId(second).isEmpty();
    const QList<CatalogEntry> &kept = keepFirst ? first : second;
    const QList<CatalogEntry> &moved = keepFirst ? second : first;
    QString target = flatpakId(kept);
    if (target.isEmpty()) {
        target = anyId(kept);
    }
    if (target.isEmpty()) {
        target = entrySelector(kept.first());
    }
    const QString from = anyId(moved).isEmpty() ? entrySelector(moved.first()) : anyId(moved);
    return QStringLiteral("# data/app-aliases.yaml\n%1: %2").arg(yamlScalar(from), yamlScalar(target));
}

QUrl matchReportUrl(MatchReportKind kind, const QList<CatalogEntry> &first, const QList<CatalogEntry> &second,
                    const QString &appVersion)
{
    const bool same = kind == MatchReportKind::Same;
    const QString one = first.isEmpty() ? QString() : label(first.first());
    const QString other = second.isEmpty() ? QString() : label(second.first());
    const QString title = same ? QStringLiteral("Same app, shown apart: %1 and %2").arg(one, other)
                               : QStringLiteral("Not the same app: %1 and %2").arg(one, other);

    QStringList rows{QStringLiteral("| | Source | Package | Name | Version | AppStream id | Desktop file | Homepage |"),
                     QStringLiteral("|---|---|---|---|---|---|---|---|")};
    auto add = [&](const QString &where, const QList<CatalogEntry> &side) {
        for (const CatalogEntry &e : side.mid(0, MaxRows)) {
            const QString source = QLatin1String(sourceLabel(e.ref.source)) +
                                   (e.origin.isEmpty() ? QString() : QLatin1String(" (") + e.origin + QLatin1Char(')'));
            rows << QStringLiteral("| %1 | %2 | %3 | %4 | %5 | %6 | %7 | %8 |")
                        .arg(where, cell(source), cell(entrySelector(e)), cell(e.name), cell(e.version),
                             cell(e.appstreamId), cell(e.launchable), cell(e.homepage));
        }
    };
    add(same ? QStringLiteral("card 1") : QStringLiteral("**reported**"), first);
    add(same ? QStringLiteral("card 2") : QStringLiteral("same card"), second);

    // Encoded by hand: a form-style query reads "+" as a space, and versions like "1.2+git" have one.
    const QList<std::pair<const char *, QString>> fields{
        {"template", QStringLiteral("app-match.yml")},
        {"title", title},
        {"kind", same ? QStringLiteral("Same app, shown as separate results")
                      : QStringLiteral("Not the same app, shown on one card")},
        {"entries", rows.join(QLatin1Char('\n'))},
        {"suggestion", matchReportSuggestion(kind, first, second)},
        {"version", appVersion},
    };
    QByteArray query;
    for (const auto &[key, value] : fields) {
        if (!query.isEmpty()) {
            query += '&';
        }
        query += key;
        query += '=';
        query += QUrl::toPercentEncoding(value);
    }
    QUrl url(QStringLiteral("https://github.com/localzuk/Wrangler/issues/new"));
    url.setQuery(QString::fromLatin1(query), QUrl::StrictMode);
    return url;
}
} // namespace Wrangler

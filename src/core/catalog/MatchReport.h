// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"

#include <QUrl>

namespace Wrangler
{
// A report that the catalogue matcher got two apps wrong, as a new GitHub issue filled in from the app's issue form
// (.github/ISSUE_TEMPLATE/app-match.yml). Opening the link sends nothing: the user reads it, adds a comment and
// submits it themselves. It names only the catalogue entries and Wrangler's version, nothing about the system.
enum class MatchReportKind {
    NotSame, // `first` (one entry) was put on the card with `second` (the rest of that card), and is another app
    Same,    // `first` and `second` are two cards' entries that are one app
};

QUrl matchReportUrl(MatchReportKind kind, const QList<CatalogEntry> &first, const QList<CatalogEntry> &second,
                    const QString &appVersion);

// The line for data/app-apart.yaml or data/app-aliases.yaml that would fix it for everyone.
QString matchReportSuggestion(MatchReportKind kind, const QList<CatalogEntry> &first,
                              const QList<CatalogEntry> &second);
} // namespace Wrangler

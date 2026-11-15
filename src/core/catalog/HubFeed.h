// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"

namespace Wrangler
{
// The AppImageHub community catalogue (appimage.github.io/feed.json). It is unverified: nobody checks these apps, so
// it is off by default and everything installed from it carries a warning.
// "Foo/icons/512x512/foo.png" from the feed becomes the icon's address on AppImageHub; anything that is not a plain
// relative .png/.svg path gives "".
QString hubIconUrl(const QString &relativePath);
QList<CatalogEntry> parseHubFeed(const QByteArray &json);
// Entries are cached next to the index so rebuilds do not need the network.
bool saveHubCache(const QString &file, const QList<CatalogEntry> &entries);
QList<CatalogEntry> loadHubCache(const QString &file);
} // namespace Wrangler

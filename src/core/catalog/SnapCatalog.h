// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/AppDetails.h"
#include "catalog/CatalogTypes.h"

namespace Wrangler
{
// snapd's `/v2/find` answer as catalogue entries. Parsing is separate from fetching so tests can feed recorded JSON.
QList<CatalogEntry> parseSnapFind(const QByteArray &json);
// Asks snapd (which talks to the Snap store) for `query`. Online only; blocking, call from a worker thread.
QList<CatalogEntry> snapFind(const QString &socketPath, const QString &query);

// One snap's page from the Snap store, for a snap with no AppStream data to borrow: its long description (plain text
// turned into paragraphs and lists), screenshots, links and publisher. Empty when the store does not know it.
AppDetails parseSnapDetails(const QByteArray &json);
// Asks snapd for `/v2/find?name=<snap>`. Online only; blocking, call from a worker thread.
AppDetails snapDetails(const QString &socketPath, const QString &snapName);
// The same facts for a snap installed here, from snapd's own record (`/v2/snaps/<snap>`): no network.
AppDetails installedSnapDetails(const QString &socketPath, const QString &snapName);
} // namespace Wrangler

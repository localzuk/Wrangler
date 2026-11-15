// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"

namespace Wrangler
{
// snapd's `/v2/find` answer as catalogue entries. Parsing is separate from fetching so tests can feed recorded JSON.
QList<CatalogEntry> parseSnapFind(const QByteArray &json);
// Asks snapd (which talks to the Snap store) for `query`. Online only; blocking, call from a worker thread.
QList<CatalogEntry> snapFind(const QString &socketPath, const QString &query);
} // namespace Wrangler

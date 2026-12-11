// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace Wrangler
{
// "https://www.krita.org/en/" and "http://krita.org/en" are the same place: lower case, no scheme, no "www.", no
// trailing slash, no query or fragment.
QString normalisedHomepage(QString url);

// Whether two sources state the same homepage closely enough to say they package the same project. A bare code host
// or desktop project site ("github.com", "kde.org") says nothing about which app it is, so it never counts.
bool sameHomepage(const QString &a, const QString &b);
} // namespace Wrangler

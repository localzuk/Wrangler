// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class KAboutData;

namespace Wrangler
{
// Adds what Wrangler is built on to the About page: the libraries it links (with the versions in use where the
// library reports one), the programs it calls, and, as credits, the online services it reads from. Qt, KDE
// Frameworks and the kernel are listed by the About page itself.
void addAboutComponents(KAboutData &about);
} // namespace Wrangler

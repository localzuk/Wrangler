// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace Wrangler
{
// The categories offered for exploring the catalogue. Each one gathers several of the freedesktop.org categories that
// AppStream uses (a Flatpak is "Network;WebBrowser;", a KDE app "Qt;KDE;Graphics;2DGraphics;"), so people see ten
// sensible groups rather than a hundred raw tags.
struct BrowseCategory {
    QString key;     // stable id, e.g. "graphics"
    QString name;    // translated by the UI through the key; this is the English name
    QString icon;    // theme icon
    QStringList raw; // freedesktop categories that belong to it
};

const QList<BrowseCategory> &browseCategories();
// nullptr if `key` is not one of them.
const BrowseCategory *browseCategory(const QString &key);
// Every freedesktop category any of the explorable groups uses; "other" is everything outside this set.
QStringList allBrowseCategoryTags();
} // namespace Wrangler

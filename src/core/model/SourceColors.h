// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QList>

#include <cmath>

namespace Wrangler
{
// The one palette for sources (Native, Aur, Flatpak, Snap, AppImage). Every entry reads with white text on top at
// WCAG AA (4.5:1); tst_sourcecolors enforces that, so a change here cannot quietly make badges unreadable.
inline QColor sourceColor(int source)
{
    static const QColor c[] = {QColor(0x1c, 0x6e, 0xa4), QColor(0xb3, 0x4f, 0x00), QColor(0x8e, 0x44, 0xad),
                               QColor(0xc0, 0x28, 0x3a), QColor(0x1e, 0x7e, 0x46), QColor(0x00, 0x79, 0x8c),
                               QColor(0x6a, 0x4c, 0x93), QColor(0xb0, 0x6a, 0x12)};
    return (source >= 0 && source < 8) ? c[source] : QColor(0x5f, 0x6b, 0x6d);
}
inline QColor statusAddedColor()
{
    return QColor(0x1e, 0x7e, 0x46);
}
inline QColor statusUpgradedColor()
{
    return QColor(0x1c, 0x6e, 0xa4);
}
inline QColor statusRemovedColor()
{
    return QColor(0xc0, 0x28, 0x3a);
}

inline double relativeLuminance(const QColor &c)
{
    auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}
inline double contrastRatio(const QColor &a, const QColor &b)
{
    const double la = relativeLuminance(a), lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
} // namespace Wrangler

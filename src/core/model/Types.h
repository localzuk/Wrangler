// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

namespace Wrangler
{
Q_NAMESPACE

enum class Source { Native, Aur, Flatpak, Snap, AppImage };
Q_ENUM_NS(Source)

enum class Kind {
    Application,
    CliTool,
    Runtime,
    Library,
    Font,
    DriverFirmware,
    KernelBoot,
    DesktopComponent,
    DevTool,
    LanguageModule,
    ThemeIcons,
    MetaGroup,
    Data,
};
Q_ENUM_NS(Kind)

enum class EdgeType {
    Depends,
    OptDepends,
    MakeDepends,
    FlatpakRuntime,
    FlatpakExtension,
    SnapBase,
    SnapContent,
    Provides
};
Q_ENUM_NS(EdgeType)

enum class RemoveMode { Only, WithExclusiveDeps, WithConfig };
Q_ENUM_NS(RemoveMode)

QString sourceName(Source source);
QString kindName(Kind kind);
} // namespace Wrangler

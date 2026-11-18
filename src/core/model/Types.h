// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

namespace Wrangler
{
Q_NAMESPACE

// Container is what a container engine (Podman) holds: images, containers and volumes.
// Game is not a package manager: it is what Steam, Lutris and Heroic report (read-only; the launcher manages them).
// Unmanaged is software somebody installed by hand in /opt or /usr/local: no package manager knows about it.
enum class Source { Native, Aur, Flatpak, Snap, AppImage, Game, Container, Unmanaged };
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

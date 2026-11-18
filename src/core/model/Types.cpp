// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/Types.h"

#include <KLocalizedString>

namespace Wrangler
{
QString sourceName(Source source)
{
    switch (source) {
    case Source::Native:
        return i18nc("package source", "Native");
    case Source::Aur:
        return i18nc("package source", "AUR");
    case Source::Flatpak:
        return i18nc("package source", "Flatpak");
    case Source::Snap:
        return i18nc("package source", "Snap");
    case Source::AppImage:
        return i18nc("package source", "AppImage");
    case Source::Game:
        return i18nc("package source", "Games");
    case Source::Container:
        return i18nc("package source", "Containers");
    case Source::Unmanaged:
        return i18nc("package source", "Unmanaged");
    }
    return {};
}

QString kindName(Kind kind)
{
    switch (kind) {
    case Kind::Application:
        return i18nc("item kind", "Application");
    case Kind::CliTool:
        return i18nc("item kind", "CLI tool");
    case Kind::Runtime:
        return i18nc("item kind", "Runtime");
    case Kind::Library:
        return i18nc("item kind", "Library");
    case Kind::Font:
        return i18nc("item kind", "Font");
    case Kind::DriverFirmware:
        return i18nc("item kind", "Driver/Firmware");
    case Kind::KernelBoot:
        return i18nc("item kind", "Kernel/Boot");
    case Kind::DesktopComponent:
        return i18nc("item kind", "Desktop component");
    case Kind::DevTool:
        return i18nc("item kind", "Dev tool");
    case Kind::LanguageModule:
        return i18nc("item kind", "Language module");
    case Kind::ThemeIcons:
        return i18nc("item kind", "Theme/Icons");
    case Kind::MetaGroup:
        return i18nc("item kind", "Meta/Group");
    case Kind::Data:
        return i18nc("item kind", "Data");
    }
    return {};
}
} // namespace Wrangler

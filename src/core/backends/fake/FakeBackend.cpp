// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"

#include <QHash>

#include <QFuture>

namespace Wrangler
{
namespace
{
constexpr qint64 MiB = 1024 * 1024;

Item make(Source s, const char *id, const char *name, const char *ver, const char *summary, qint64 sizeMiB, Kind kind,
          bool expl, const char *origin)
{
    Item i;
    i.ref = {s, QString::fromLatin1(id)};
    i.name = QString::fromLatin1(name);
    i.version = QString::fromLatin1(ver);
    i.summary = QString::fromLatin1(summary);
    i.installedSize = sizeMiB * MiB;
    i.downloadSize = sizeMiB * MiB / 3;
    i.kind = kind;
    i.explicitlyInstalled = expl;
    i.origin = QString::fromLatin1(origin);
    return i;
}

// Stock theme icons (present in every Breeze install), so screenshots and demos look the same everywhere.
QString fakeIcon(const QString &id)
{
    static const QHash<QString, QString> icons = {
        {QStringLiteral("krita"), QStringLiteral("applications-graphics")},
        {QStringLiteral("org.kde.krita"), QStringLiteral("applications-graphics")},
        {QStringLiteral("firefox"), QStringLiteral("internet-web-browser")},
        {QStringLiteral("kate"), QStringLiteral("accessories-text-editor")},
        {QStringLiteral("htop"), QStringLiteral("utilities-terminal")},
        {QStringLiteral("org.videolan.VLC"), QStringLiteral("applications-multimedia")},
        {QStringLiteral("spotify"), QStringLiteral("applications-multimedia")},
        {QStringLiteral("curseforge"), QStringLiteral("applications-games")},
        {QStringLiteral("GitHub-Copilot"), QStringLiteral("applications-development")},
        {QStringLiteral("paru"), QStringLiteral("system-software-install")},
    };
    return icons.value(id);
}

void dep(Inventory &inv, Source fs, const char *from, Source ts, const char *to, EdgeType t = EdgeType::Depends)
{
    inv.edges.append({{fs, QString::fromLatin1(from)}, {ts, QString::fromLatin1(to)}, t, {}});
}
} // namespace

FakeBackend::FakeBackend(QObject *parent) : Backend(parent), m_inventory(fixture()) {}

Inventory FakeBackend::fixture()
{
    using S = Source;
    using K = Kind;
    Inventory inv;
    inv.items = {
        make(S::Native, "krita", "krita", "5.2.9-1", "Edit and paint images", 98, K::Application, true, "extra"),
        make(S::Native, "firefox", "firefox", "133.0-1", "Standalone web browser from mozilla.org", 260, K::Application,
             true, "extra"),
        make(S::Native, "kate", "kate", "24.12.0-1", "Advanced text editor", 22, K::Application, true, "extra"),
        make(S::Native, "htop", "htop", "3.3.0-1", "Interactive process viewer", 1, K::CliTool, true, "extra"),
        make(S::Native, "qt6-base", "qt6-base", "6.12.0-5", "A cross-platform application framework", 52, K::Library,
             false, "extra"),
        make(S::Native, "mesa", "mesa", "24.3.0-1", "Open-source OpenGL implementation", 190, K::Library, false,
             "extra"),
        make(S::Native, "libva", "libva", "2.22.0-1", "Video Acceleration API", 1, K::Library, false, "extra"),
        make(S::Native, "ttf-dejavu", "ttf-dejavu", "2.37-8", "Font family based on Bitstream Vera", 5, K::Font, false,
             "extra"),
        make(S::Native, "linux-cachyos", "linux-cachyos", "6.12.1-1", "The Linux EEVDF-BORE scheduler kernel", 140,
             K::KernelBoot, true, "cachyos"),
        make(S::Native, "python-numpy", "python-numpy", "2.1.3-1", "Scientific tools for Python", 33, K::LanguageModule,
             false, "extra"),
        make(S::Native, "old-helper-lib", "old-helper-lib", "1.0-1", "Nothing needs this any more (orphan)", 4,
             K::Library, false, "extra"),
        make(S::Aur, "paru", "paru", "2.0.4-1", "Feature packed AUR helper", 8, K::CliTool, true, "aur"),
        make(S::Flatpak, "org.kde.krita", "Krita", "5.2.9", "Edit and paint images", 410, K::Application, true,
             "flathub"),
        make(S::Flatpak, "org.videolan.VLC", "VLC", "3.0.21", "Multimedia player", 320, K::Application, true,
             "flathub"),
        make(S::Flatpak, "org.kde.Platform//6.8", "KDE Platform", "6.8", "KDE runtime", 900, K::Runtime, false,
             "flathub"),
        make(S::Flatpak, "org.freedesktop.Platform//24.08", "Freedesktop Platform", "24.08", "Base runtime", 650,
             K::Runtime, false, "flathub"),
        make(S::Snap, "firefox", "firefox", "133.0", "Mozilla Firefox web browser", 280, K::Application, true,
             "stable"),
        make(S::Snap, "spotify", "spotify", "1.2.52", "Music streaming", 310, K::Application, true, "stable"),
        make(S::Snap, "core22", "core22", "1747", "Runtime environment based on Ubuntu 22.04", 75, K::Runtime, false,
             "stable"),
        make(S::Snap, "gnome-42-2204", "gnome-42-2204", "176", "GNOME runtime content snap", 480, K::Runtime, false,
             "stable"),
        make(S::Game, "steam:1", "Factorio", "", "Automation and logistics", 1500, K::Application, true, "Steam"),
        make(S::Game, "steam:2", "Stardew Valley", "", "Farming and life simulation", 650, K::Application, true,
             "Steam"),
        make(S::Game, "steam:3", "Baldur's Gate 3", "", "Role-playing adventure", 142000, K::Application, true,
             "Steam"),
        make(S::Game, "heroic:4", "DREDGE", "", "GOG", 1400, K::Application, true, "Heroic"),
        make(S::Game, "lutris:5", "Ubisoft Connect", "", "wine, 1 game installed inside it is listed separately", 1400,
             K::Application, true, "Lutris"),
        make(S::Game, "lutris:6", "Anno 117", "", "Installed by Ubisoft Connect (in Lutris)", 115000, K::Application,
             true, "Lutris"),
        make(S::Game, "steam:tool:1", "Proton Experimental", "", "Steam runtime or compatibility tool", 1470,
             K::Runtime, false, "Steam"),
        make(S::Game, "lutris:7", "GE-Proton10-27", "", "wine runner", 1390, K::Runtime, false, "Lutris"),
        make(S::AppImage, "curseforge", "CurseForge", "1.2", "Mod manager (also in ~/Downloads)", 190, K::Application,
             true, "~/Applications"),
        make(S::AppImage, "GitHub-Copilot", "GitHub Copilot", "0.9", "Copilot desktop client", 160, K::Application,
             true, "~/Applications"),
    };
    for (Item &it : inv.items) {
        it.icon = fakeIcon(it.ref.id);
        if (it.ref.source == S::Game && it.icon.isEmpty()) {
            it.icon =
                it.kind == K::Runtime ? QStringLiteral("preferences-system") : QStringLiteral("applications-games");
        }
    }
    for (Item &i : inv.items) {
        i.category = i.ref.source == S::Game
                         ? (i.kind == K::Runtime ? QStringLiteral("Game runtimes") : QStringLiteral("Games"))
                     : i.kind == K::Application ? QStringLiteral("Apps")
                                                : QStringLiteral("Building blocks");
    }

    dep(inv, S::Native, "krita", S::Native, "qt6-base");
    dep(inv, S::Native, "krita", S::Native, "python-numpy", EdgeType::OptDepends);
    dep(inv, S::Native, "firefox", S::Native, "libva");
    dep(inv, S::Native, "firefox", S::Native, "ttf-dejavu");
    dep(inv, S::Native, "kate", S::Native, "qt6-base");
    dep(inv, S::Native, "qt6-base", S::Native, "mesa");
    dep(inv, S::Native, "libva", S::Native, "mesa");
    dep(inv, S::Flatpak, "org.kde.krita", S::Flatpak, "org.kde.Platform//6.8", EdgeType::FlatpakRuntime);
    dep(inv, S::Flatpak, "org.videolan.VLC", S::Flatpak, "org.kde.Platform//6.8", EdgeType::FlatpakRuntime);
    dep(inv, S::Flatpak, "org.kde.Platform//6.8", S::Flatpak, "org.freedesktop.Platform//24.08",
        EdgeType::FlatpakRuntime);
    dep(inv, S::Snap, "firefox", S::Snap, "core22", EdgeType::SnapBase);
    dep(inv, S::Snap, "firefox", S::Snap, "gnome-42-2204", EdgeType::SnapContent);
    dep(inv, S::Snap, "spotify", S::Snap, "core22", EdgeType::SnapBase);
    return inv;
}

QFuture<Inventory> FakeBackend::loadInstalled()
{
    return QtFuture::makeReadyValueFuture(m_inventory);
}

QFuture<QList<CatalogEntry>> FakeBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> FakeBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> FakeBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> FakeBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *FakeBackend::execute(const InstallPlan &)
{
    return nullptr; // The fake backend never changes anything.
}
} // namespace Wrangler

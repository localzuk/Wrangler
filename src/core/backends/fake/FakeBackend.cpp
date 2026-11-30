// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/fake/FakeBackend.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QUrl>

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
    // AppStream ids, as the categoriser and the Flatpak backend find them, so app pages have details to show.
    static const QHash<QString, QString> appstream = {
        {QStringLiteral("krita"), QStringLiteral("org.kde.krita")},
        {QStringLiteral("org.kde.krita"), QStringLiteral("org.kde.krita")},
        {QStringLiteral("kate"), QStringLiteral("org.kde.kate")},
        {QStringLiteral("firefox"), QStringLiteral("org.mozilla.firefox")},
        {QStringLiteral("org.videolan.VLC"), QStringLiteral("org.videolan.VLC")},
    };
    // Games: real Steam app ids, so ProtonDB badges (answered by fakeProtonDb, nothing is fetched) look as they would.
    struct GameFacts {
        const char *id, *appid, *from, *platform;
    };
    static const GameFacts games[] = {
        {"steam:1", "427520", "steam", "linux"},    // Factorio: native
        {"steam:2", "413150", "steam", "linux"},    // Stardew Valley: native
        {"steam:3", "1086940", "steam", "windows"}, // Baldur's Gate 3: Windows only, through Proton
        {"heroic:4", "1562430", "umu", "windows"},  // DREDGE from GOG, matched through the umu database
        {"lutris:6", "", "", "windows"},            // Anno 117: not on Steam here, so no rating
        {"lutris:5", "", "", "windows"},            // Ubisoft Connect: a store, not a game
    };
    for (Item &i : inv.items) {
        if (i.kind == K::Application && i.ref.source != S::Game) {
            i.appstreamId = appstream.value(i.ref.id);
        }
        for (const GameFacts &g : games) {
            if (i.ref.source == S::Game && i.ref.id == QLatin1String(g.id)) {
                i.steamAppId = QString::fromLatin1(g.appid);
                i.steamAppIdFrom = QString::fromLatin1(g.from);
                i.platform = QString::fromLatin1(g.platform);
            }
        }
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

namespace
{
// A made-up screenshot: a window-like picture in the app's colour with its name, saved once to a temporary folder.
QString drawScreenshot(const QString &name, int n, const QColor &colour)
{
    const QString dir = QDir::tempPath() + QStringLiteral("/wrangler-fake-screenshots");
    const QString file =
        dir + QLatin1Char('/') + QString(name).remove(QLatin1Char(' ')) + QString::number(n) + QStringLiteral(".png");
    if (QFileInfo::exists(file)) {
        return QUrl::fromLocalFile(file).toString();
    }
    QDir().mkpath(dir);
    QImage img(1280, 800, QImage::Format_RGB32);
    img.fill(colour.darker(160 + n * 20));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(0, 0, 1280, 56, colour.darker(120));
    p.fillRect(0, 56, 260, 744, colour.darker(200));
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setPixelSize(28);
    p.setFont(f);
    p.drawText(QRect(24, 0, 1000, 56), Qt::AlignVCenter, name);
    for (int i = 0; i < 6; ++i) {
        p.fillRect(QRect(24, 90 + i * 60, 210, 36), colour.darker(140 + i * 10));
    }
    p.setBrush(colour.lighter(130));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRect(320 + n * 40, 120, 860 - n * 80, 600), 24, 24);
    p.setPen(Qt::white);
    f.setPixelSize(64);
    p.setFont(f);
    p.drawText(QRect(320, 120, 860, 600), Qt::AlignCenter, QStringLiteral("%1 · %2").arg(name).arg(n));
    p.end();
    img.save(file);
    return QUrl::fromLocalFile(file).toString();
}
} // namespace

AppDetails FakeBackend::appDetails(const QString &appstreamId, bool preferFlatpak)
{
    struct Fixture {
        const char *id, *name, *colour, *description, *developer;
        int shots;
        QList<AppLink> links;
    };
    static const QList<Fixture> fixtures = {
        {"org.kde.krita",
         "Krita",
         "#3daee9",
         "<p>Krita is the full-featured digital art studio.</p><p>It is perfect for sketching and painting, and "
         "presents an end-to-end solution for creating digital painting files from scratch by masters.</p>"
         "<ul><li>Intuitive user interface that stays out of your way</li><li>Over 100 professionally made brushes"
         "</li><li>Brush stabilizers for shaky hands</li><li>Wrap-around mode for seamless textures</li></ul>",
         "KDE",
         3,
         {{QStringLiteral("homepage"), QStringLiteral("https://krita.org/")},
          {QStringLiteral("bugtracker"), QStringLiteral("https://bugs.kde.org/enter_bug.cgi?product=krita")},
          {QStringLiteral("help"), QStringLiteral("https://docs.krita.org/")},
          {QStringLiteral("donation"), QStringLiteral("https://fund.krita.org/")},
          {QStringLiteral("translate"), QStringLiteral("https://l10n.kde.org/")},
          {QStringLiteral("vcs-browser"), QStringLiteral("https://invent.kde.org/graphics/krita")},
          {QStringLiteral("contribute"), QStringLiteral("https://krita.org/en/get-involved/")}}},
        {"org.kde.kate",
         "Kate",
         "#1d99f3",
         "<p>Kate is a multi-document editor with syntax highlighting for over 300 languages.</p>"
         "<p>It has <em>split views</em>, a built-in terminal, sessions and plugins.</p>",
         "KDE",
         2,
         {{QStringLiteral("homepage"), QStringLiteral("https://kate-editor.org/")},
          {QStringLiteral("bugtracker"), QStringLiteral("https://bugs.kde.org/enter_bug.cgi?product=kate")}}},
        {"org.mozilla.firefox",
         "Firefox",
         "#e66000",
         "<p>Firefox is a fast, private web browser from Mozilla.</p>",
         "Mozilla",
         1,
         {{QStringLiteral("homepage"), QStringLiteral("https://www.mozilla.org/firefox/")},
          {QStringLiteral("faq"), QStringLiteral("https://support.mozilla.org/")}}},
        {"org.videolan.VLC",
         "VLC",
         "#ff8800",
         "<p>VLC plays most multimedia files, discs, devices and network streams.</p>",
         "VideoLAN",
         2,
         {{QStringLiteral("homepage"), QStringLiteral("https://www.videolan.org/vlc/")},
          {QStringLiteral("donation"), QStringLiteral("https://www.videolan.org/contribute.html#money")}}},
    };
    for (const Fixture &f : fixtures) {
        if (appstreamId != QLatin1String(f.id)) {
            continue;
        }
        AppDetails d;
        d.appstreamId = appstreamId;
        d.flatpak = preferFlatpak;
        d.description = QString::fromUtf8(f.description);
        d.developer = QString::fromUtf8(f.developer);
        d.links = f.links;
        for (int n = 1; n <= f.shots; ++n) {
            const QString url = drawScreenshot(QString::fromUtf8(f.name), n, QColor(QString::fromLatin1(f.colour)));
            d.screenshots.append({url, url, n == 1 ? QStringLiteral("The main window") : QString()});
        }
        return d;
    }
    return {};
}

std::optional<ProtonRating> FakeBackend::protonDbAnswer(const QString &appid)
{
    ProtonRating r;
    r.fetched = QDateTime::currentDateTime();
    if (appid == QLatin1String("1086940")) {
        r = {true,
             QStringLiteral("platinum"),
             QStringLiteral("platinum"),
             QStringLiteral("platinum"),
             QStringLiteral("strong"),
             3020,
             0.92,
             QDateTime::currentDateTime()};
    } else if (appid == QLatin1String("1562430")) {
        r = {true,
             QStringLiteral("gold"),
             QStringLiteral("platinum"),
             QStringLiteral("platinum"),
             QStringLiteral("good"),
             211,
             0.81,
             QDateTime::currentDateTime()};
    }
    return r; // anything else: no reports yet
}

QString FakeBackend::flatpakPermissions(const QString &itemId)
{
    if (itemId.contains(QLatin1String("org.kde.krita"))) {
        return QStringLiteral("[Context]\nshared=network;ipc;\nsockets=x11;wayland;pulseaudio;fallback-x11;\n"
                              "devices=dri;\nfilesystems=home;xdg-pictures;/media:ro;\n\n[Session Bus Policy]\n"
                              "org.freedesktop.Notifications=talk\norg.kde.StatusNotifierWatcher=talk\n");
    }
    if (itemId.contains(QLatin1String("org.videolan.VLC"))) {
        return QStringLiteral("[Context]\nshared=network;ipc;\nsockets=wayland;fallback-x11;pulseaudio;\n"
                              "devices=all;\nfilesystems=xdg-music;xdg-videos;xdg-run/gvfs;\n\n[Session Bus Policy]\n"
                              "org.mpris.MediaPlayer2.vlc=own\norg.freedesktop.ScreenSaver=talk\n");
    }
    return {};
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

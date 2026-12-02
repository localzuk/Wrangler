// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "categorise/Categoriser.h"

#include "categorise/Yaml.h"
#include "model/SettingsFile.h"

#include <AppStreamQt/component.h>
#include <AppStreamQt/pool.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QMetaEnum>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>

namespace Wrangler
{
namespace
{
Kind kindFromString(const QString &s, Kind fallback)
{
    const QMetaEnum me = QMetaEnum::fromType<Kind>();
    bool ok = false;
    const int v = me.keyToValue(s.toLatin1().constData(), &ok);
    return ok ? static_cast<Kind>(v) : fallback;
}

Kind kindFromAppStream(AppStream::Component::Kind k)
{
    using C = AppStream::Component;
    switch (k) {
    case C::KindDesktopApp:
        return Kind::Application;
    case C::KindConsoleApp:
        return Kind::CliTool;
    case C::KindFont:
        return Kind::Font;
    case C::KindDriver:
    case C::KindFirmware:
        return Kind::DriverFirmware;
    case C::KindRuntime:
        return Kind::Runtime;
    case C::KindIconTheme:
        return Kind::ThemeIcons;
    default:
        return Kind::Data; // Generic/addon/etc: no opinion
    }
}
} // namespace

Categoriser::Categoriser() : Categoriser(Options{}) {}

Categoriser::Categoriser(const Options &options) : m_opt(options)
{
    if (m_opt.overridesFile.isEmpty()) {
        m_opt.overridesFile = defaultOverridesFile();
    }
    QFile f(m_opt.rulesResource);
    if (f.open(QIODevice::ReadOnly)) {
        QString err;
        m_rules = parseYaml(f.readAll(), &err).toObject();
        if (!err.isEmpty()) {
            qWarning("categories.yaml: %s", qPrintable(err));
        }
    }
    loadOverrides();
    if (m_opt.useAppStream) {
        loadAppStream();
    }
}

QString Categoriser::defaultOverridesFile()
{
    return SettingsFile::defaultPath();
}

QString Categoriser::kindKey(Kind kind)
{
    return QString::fromLatin1(QMetaEnum::fromType<Kind>().valueToKey(int(kind)));
}

Kind Categoriser::kindFromKey(const QString &key, Kind fallback)
{
    return kindFromString(key, fallback);
}

bool Categoriser::writeOverride(const QString &file, const ItemRef &ref, Kind kind, const QString &category)
{
    QSettings s(file, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Overrides"));
    s.setValue(overrideKey(ref), QString(kindKey(kind) + QLatin1Char(';') + category));
    s.endGroup();
    s.sync();
    return s.status() == QSettings::NoError;
}

bool Categoriser::removeOverride(const QString &file, const ItemRef &ref)
{
    QSettings s(file, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Overrides"));
    s.remove(overrideKey(ref));
    s.endGroup();
    s.sync();
    return s.status() == QSettings::NoError;
}

QStringList Categoriser::taxonomy()
{
    return {QStringLiteral("Internet"),
            QStringLiteral("Office"),
            QStringLiteral("Graphics"),
            QStringLiteral("Multimedia"),
            QStringLiteral("Games"),
            QStringLiteral("Development"),
            QStringLiteral("Education"),
            QStringLiteral("Science"),
            QStringLiteral("Utilities"),
            QStringLiteral("System Tools"),
            QStringLiteral("Settings"),
            QStringLiteral("Kernel & Boot"),
            QStringLiteral("Drivers & Firmware"),
            QStringLiteral("Desktop (Plasma/KDE)"),
            QStringLiteral("Display & Audio stack"),
            QStringLiteral("Networking"),
            QStringLiteral("Fonts"),
            QStringLiteral("Themes"),
            QStringLiteral("Libraries"),
            QStringLiteral("Language runtimes & modules"),
            QStringLiteral("Flatpak runtimes"),
            QStringLiteral("Snap bases"),
            QStringLiteral("Dev toolchains")};
}

QString Categoriser::overrideKey(const ItemRef &ref)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(QString::number(int(ref.source)) + QLatin1Char(':') + ref.id));
}

void Categoriser::loadOverrides()
{
    QSettings s(m_opt.overridesFile, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Overrides"));
    for (const QString &k : s.childKeys()) {
        m_overrides.insert(k, s.value(k).toString());
    }
}

void Categoriser::loadAppStream()
{
    AppStream::Pool pool;
    pool.setFlags(AppStream::Pool::FlagLoadOsCatalog);
    if (!pool.load()) {
        qWarning("AppStream pool failed to load: %s", qPrintable(pool.lastError()));
        return;
    }
    const auto boxed = pool.components();
    for (const AppStream::Component &c : boxed) {
        AppStreamHit hit;
        hit.kind = kindFromAppStream(c.kind());
        hit.categories = c.categories();
        hit.id = c.id();
        m_appStreamById.insert(hit.id, hit);
        for (const QString &pkg : c.packageNames()) {
            // Prefer components that are actual applications when a package ships several.
            auto it = m_appStreamByPkg.find(pkg);
            if (it == m_appStreamByPkg.end() || (it->kind == Kind::Data && hit.kind != Kind::Data)) {
                m_appStreamByPkg.insert(pkg, hit);
            }
        }
    }
}

QString Categoriser::uiCategoryForFreedesktop(const QStringList &c)
{
    struct Map {
        const char *fd;
        const char *ui;
    };
    // Order matters: more specific main categories first.
    static const Map map[] = {
        {"Game", "Games"},          {"Network", "Internet"},  {"WebBrowser", "Internet"},
        {"Office", "Office"},       {"Graphics", "Graphics"}, {"AudioVideo", "Multimedia"},
        {"Audio", "Multimedia"},    {"Video", "Multimedia"},  {"Development", "Development"},
        {"Education", "Education"}, {"Science", "Science"},   {"Settings", "Settings"},
        {"System", "System Tools"}, {"Utility", "Utilities"},
    };
    for (const Map &m : map) {
        if (c.contains(QLatin1String(m.fd))) {
            return QString::fromLatin1(m.ui);
        }
    }
    return {};
}

void Categoriser::classify(Item &item) const
{
    const bool nativeLike = item.ref.source == Source::Native || item.ref.source == Source::Aur;
    const Kind backendKind = item.kind; // non-native backends decide the kind themselves
    auto keepBackendKind = [&] { return !nativeLike; };

    // 1. user override
    const auto ov = m_overrides.constFind(overrideKey(item.ref));
    if (ov != m_overrides.constEnd()) {
        const QStringList parts = ov->split(QLatin1Char(';'));
        if (parts.size() == 2) {
            item.kind = kindFromString(parts[0], item.kind);
            item.category = parts[1];
            item.categoryReason = QStringLiteral("user override");
            return;
        }
    }

    // Games and the runtimes behind them: the launcher decided what they are.
    if (item.ref.source == Source::Game) {
        item.category = item.kind == Kind::Runtime ? QStringLiteral("Game runtimes") : QStringLiteral("Games");
        item.categoryReason = QStringLiteral("from the game launcher");
        return;
    }

    // Software installed by hand: the backend named the category, and the reason says why.
    if (item.ref.source == Source::Unmanaged) {
        item.category = QStringLiteral("Unmanaged software");
        item.categoryReason = QStringLiteral("installed by hand, outside any package manager");
        return;
    }
    // Images, containers and volumes: the backend named the category.
    if (item.ref.source == Source::Container) {
        if (item.category.isEmpty()) {
            item.category = QStringLiteral("Containers");
        }
        item.categoryReason = QStringLiteral("from the container engine");
        return;
    }

    // 2. AppStream
    const AppStreamHit *hit = nullptr;
    if (!item.appstreamId.isEmpty()) {
        const auto it = m_appStreamById.constFind(item.appstreamId);
        if (it != m_appStreamById.constEnd()) {
            hit = &*it;
        }
    }
    if (!hit && nativeLike) {
        const auto it = m_appStreamByPkg.constFind(item.ref.id);
        if (it != m_appStreamByPkg.constEnd()) {
            hit = &*it;
        }
    }
    if (hit && item.appstreamId.isEmpty()) {
        item.appstreamId = hit->id;
    }
    if (hit && hit->kind != Kind::Data) {
        if (!keepBackendKind()) {
            item.kind = hit->kind;
        }
        QString cat = uiCategoryForFreedesktop(hit->categories);
        if (cat.isEmpty()) {
            cat = uiCategoryForFreedesktop(item.desktopCategories);
        }
        if (cat.isEmpty() && item.kind == Kind::CliTool) {
            cat = QStringLiteral("Utilities");
        }
        if (!cat.isEmpty() || item.kind != Kind::Application) {
            item.category = cat.isEmpty() ? QStringLiteral("Utilities") : cat;
            item.categoryReason = QStringLiteral("from AppStream");
            return;
        }
    }

    // 3. owned .desktop file
    if (item.hasDesktopEntry) {
        const QString cat = uiCategoryForFreedesktop(item.desktopCategories);
        if (!keepBackendKind()) {
            item.kind = item.terminalApp ? Kind::CliTool : Kind::Application;
        }
        item.category = cat.isEmpty() ? QStringLiteral("Utilities") : cat;
        item.categoryReason = QStringLiteral("from .desktop file");
        return;
    }

    // Non-native sources already know their kind; give them a category from what we have.
    if (!nativeLike) {
        item.kind = backendKind;
        item.category =
            item.kind == Kind::Application
                ? QStringLiteral("Utilities")
                : (item.kind == Kind::Runtime ? QStringLiteral("Runtimes & bases") : QStringLiteral("System Tools"));
        if (item.kind == Kind::Runtime) {
            item.category =
                item.ref.source == Source::Snap ? QStringLiteral("Snap bases") : QStringLiteral("Flatpak runtimes");
        }
        item.categoryReason = QStringLiteral("from source type");
        return;
    }

    // 4. packaging signals: pacman groups
    const QJsonObject groups = m_rules.value(QLatin1String("groups")).toObject();
    for (const QString &g : std::as_const(item.groups)) {
        if (groups.contains(g)) {
            const QJsonObject r = groups.value(g).toObject();
            item.kind = kindFromString(r.value(QLatin1String("kind")).toString(), item.kind);
            item.category = r.value(QLatin1String("category")).toString();
            item.categoryReason = QStringLiteral("group: %1").arg(g);
            return;
        }
    }
    // 4/5. name patterns (kept in categories.yaml so they are community-editable)
    for (const QJsonValue &rv : m_rules.value(QLatin1String("rules")).toArray()) {
        const QJsonObject r = rv.toObject();
        const QString glob = r.value(QLatin1String("match")).toString();
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(glob));
        if (re.match(item.name).hasMatch()) {
            item.kind = kindFromString(r.value(QLatin1String("kind")).toString(), item.kind);
            item.category = r.value(QLatin1String("category")).toString();
            item.categoryReason = QStringLiteral("rule: %1").arg(glob);
            return;
        }
    }

    // 4. file layout
    const QStringList &h = item.pathHints;
    struct Layout {
        const char *hint;
        Kind kind;
        const char *category;
    };
    static const Layout layouts[] = {
        {"modules", Kind::KernelBoot, "Kernel & Boot"},
        {"fonts", Kind::Font, "Fonts"},
    };
    for (const Layout &l : layouts) {
        if (h.contains(QLatin1String(l.hint))) {
            item.kind = l.kind;
            item.category = QString::fromLatin1(l.category);
            item.categoryReason = QStringLiteral("files: %1").arg(QLatin1String(l.hint));
            return;
        }
    }
    if (h.contains(QLatin1String("bin"))) {
        item.kind = Kind::CliTool;
        item.category = QStringLiteral("Utilities");
        item.categoryReason = QStringLiteral("files: only /usr/bin");
        if (h.contains(QLatin1String("lib")) || h.contains(QLatin1String("headers"))) {
            item.categoryReason = QStringLiteral("files: /usr/bin + libraries");
        }
        return;
    }
    if (h.contains(QLatin1String("lib")) || h.contains(QLatin1String("headers"))) {
        item.kind = Kind::Library;
        item.category = QStringLiteral("Libraries");
        item.categoryReason = QStringLiteral("files: libraries only");
        return;
    }

    // 6. fallback
    item.kind = Kind::Data;
    item.category = QStringLiteral("Uncategorised");
    item.categoryReason = QStringLiteral("no rule matched");
}

void Categoriser::apply(Inventory &inventory) const
{
    for (Item &item : inventory.items) {
        classify(item);
    }
}
} // namespace Wrangler

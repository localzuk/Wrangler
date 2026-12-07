// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/Preferences.h"

#include <QFile>

#include <QSaveFile>

#include <QFileInfo>

#include <QDir>

#include <QSettings>

namespace Wrangler
{
QStringList Preferences::allSourceNames()
{
    return {QStringLiteral("Native"), QStringLiteral("Flatpak"), QStringLiteral("Snap"), QStringLiteral("AppImage")};
}

QString Preferences::nameOf(Source s)
{
    switch (s) {
    case Source::Native:
    case Source::Aur:
        return QStringLiteral("Native");
    case Source::Flatpak:
        return QStringLiteral("Flatpak");
    case Source::Snap:
        return QStringLiteral("Snap");
    case Source::AppImage:
        return QStringLiteral("AppImage");
    case Source::Game:
        return QStringLiteral("Games");
    case Source::Container:
        return QStringLiteral("Containers");
    case Source::Unmanaged:
        return QStringLiteral("Unmanaged");
    }
    return {};
}

bool Preferences::fromName(const QString &name, Source *out)
{
    static const QHash<QString, Source> map{{QStringLiteral("Native"), Source::Native},
                                            {QStringLiteral("Flatpak"), Source::Flatpak},
                                            {QStringLiteral("Snap"), Source::Snap},
                                            {QStringLiteral("AppImage"), Source::AppImage}};
    const auto it = map.constFind(name);
    if (it == map.constEnd()) {
        return false;
    }
    *out = *it;
    return true;
}

namespace
{
QStringList sanitise(const QStringList &in)
{
    // Only known names, each once, and anything missing appended in the default order so no source disappears.
    QStringList out;
    for (const QString &n : in) {
        Source s;
        if (Preferences::fromName(n, &s) && !out.contains(n)) {
            out << n;
        }
    }
    for (const QString &n : Preferences::allSourceNames()) {
        if (!out.contains(n)) {
            out << n;
        }
    }
    return out;
}
} // namespace

Preferences::Preferences(const QString &file, QObject *parent)
    : QObject(parent), m_file(file), m_order(allSourceNames()), m_enabled(allSourceNames())
{
    QSettings s(m_file, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Preferences"));
    if (s.contains(QStringLiteral("order"))) {
        m_order = sanitise(s.value(QStringLiteral("order")).toStringList());
    }
    if (s.contains(QStringLiteral("enabled"))) {
        m_enabled.clear();
        for (const QString &n : s.value(QStringLiteral("enabled")).toStringList()) {
            Source src;
            if (fromName(n, &src)) {
                m_enabled << n;
            }
        }
    }
    m_allowSnap = s.value(QStringLiteral("allowSnapStore"), true).toBool();
    m_aur = s.value(QStringLiteral("includeAur"), false).toBool();
    m_hub = s.value(QStringLiteral("appImageHub"), false).toBool();
    m_ratings = s.value(QStringLiteral("showRatings"), true).toBool();
    m_steam = s.value(QStringLiteral("steamLibrary"), true).toBool();
    m_steamStore = s.value(QStringLiteral("steamStoreDescriptions"), true).toBool();
    m_protonDb = s.value(QStringLiteral("protonDb"), true).toBool();
    m_screenshots = s.value(QStringLiteral("fetchScreenshots"), true).toBool();
    m_refresh = s.value(QStringLiteral("refresh"), QStringLiteral("daily")).toString();
    m_news = s.value(QStringLiteral("checkNews"), true).toBool();
    m_tray = s.value(QStringLiteral("tray"), false).toBool();
    m_checkHours = qBound(1, s.value(QStringLiteral("updateCheckHours"), 6).toInt(), 168);
    m_gameFolders = s.value(QStringLiteral("gameFolders")).toStringList();
    m_tiles = s.value(QStringLiteral("browseTiles"), false).toBool();
    m_suggest = s.value(QStringLiteral("showSuggestions"), true).toBool();
    m_pageSize = pageSizes().contains(s.value(QStringLiteral("browsePageSize"), 50).toInt())
                     ? s.value(QStringLiteral("browsePageSize"), 50).toInt()
                     : 50;
    s.endGroup();
    s.beginGroup(QStringLiteral("PreferencesByCategory"));
    for (const QString &k : s.childKeys()) {
        m_categoryOrder.insert(k, sanitise(s.value(k).toStringList()));
    }
    s.endGroup();
    s.beginGroup(QStringLiteral("CatalogMatch"));
    m_split = s.value(QStringLiteral("split")).toStringList();
    m_merge = s.value(QStringLiteral("merge")).toStringList();
    s.endGroup();
    m_keptSources = s.value(QStringLiteral("SourceReview/kept")).toStringList();
}

void Preferences::save() const
{
    QSettings s(m_file, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Preferences"));
    s.setValue(QStringLiteral("order"), m_order);
    s.setValue(QStringLiteral("enabled"), m_enabled);
    s.setValue(QStringLiteral("allowSnapStore"), m_allowSnap);
    s.setValue(QStringLiteral("includeAur"), m_aur);
    s.setValue(QStringLiteral("appImageHub"), m_hub);
    s.setValue(QStringLiteral("showRatings"), m_ratings);
    s.setValue(QStringLiteral("steamLibrary"), m_steam);
    s.setValue(QStringLiteral("steamStoreDescriptions"), m_steamStore);
    s.setValue(QStringLiteral("protonDb"), m_protonDb);
    s.setValue(QStringLiteral("fetchScreenshots"), m_screenshots);
    s.setValue(QStringLiteral("refresh"), m_refresh);
    s.setValue(QStringLiteral("checkNews"), m_news);
    s.setValue(QStringLiteral("tray"), m_tray);
    s.setValue(QStringLiteral("updateCheckHours"), m_checkHours);
    s.setValue(QStringLiteral("gameFolders"), m_gameFolders);
    s.setValue(QStringLiteral("browsePageSize"), m_pageSize);
    s.setValue(QStringLiteral("browseTiles"), m_tiles);
    s.setValue(QStringLiteral("showSuggestions"), m_suggest);
    s.endGroup();
    s.beginGroup(QStringLiteral("PreferencesByCategory"));
    s.remove(QString());
    for (auto it = m_categoryOrder.cbegin(); it != m_categoryOrder.cend(); ++it) {
        s.setValue(it.key(), it.value());
    }
    s.endGroup();
    s.beginGroup(QStringLiteral("CatalogMatch"));
    s.setValue(QStringLiteral("split"), m_split);
    s.setValue(QStringLiteral("merge"), m_merge);
    s.endGroup();
    s.setValue(QStringLiteral("SourceReview/kept"), m_keptSources);
}

void Preferences::setSourceOrder(const QStringList &order)
{
    m_order = sanitise(order);
    save();
    Q_EMIT changed();
}

QVariantMap Preferences::categoryOrders() const
{
    QVariantMap m;
    for (auto it = m_categoryOrder.cbegin(); it != m_categoryOrder.cend(); ++it) {
        m.insert(it.key(), it.value());
    }
    return m;
}

void Preferences::setCategoryOrder(const QString &category, const QStringList &order)
{
    if (category.trimmed().isEmpty()) {
        return;
    }
    m_categoryOrder.insert(category.trimmed(), sanitise(order));
    save();
    Q_EMIT changed();
}

void Preferences::clearCategoryOrder(const QString &category)
{
    if (m_categoryOrder.remove(category) > 0) {
        save();
        Q_EMIT changed();
    }
}

void Preferences::setEnabledSources(const QStringList &s)
{
    m_enabled.clear();
    for (const QString &n : s) {
        Source src;
        if (fromName(n, &src) && !m_enabled.contains(n)) {
            m_enabled << n;
        }
    }
    save();
    Q_EMIT changed();
}

void Preferences::setAllowSnapStore(bool v)
{
    m_allowSnap = v;
    save();
    Q_EMIT changed();
}

void Preferences::setIncludeAur(bool v)
{
    m_aur = v;
    save();
    Q_EMIT changed();
}

void Preferences::setAppImageHub(bool v)
{
    m_hub = v;
    save();
    Q_EMIT changed();
}

void Preferences::setShowRatings(bool v)
{
    m_ratings = v;
    save();
    Q_EMIT changed();
}

void Preferences::setCheckNews(bool v)
{
    m_news = v;
    save();
    Q_EMIT changed();
}

void Preferences::setTrayEnabled(bool v)
{
    m_tray = v;
    save();
    Q_EMIT changed();
}

bool Preferences::trayAutostart() const
{
    return !m_autostartDir.isEmpty() && QFileInfo::exists(m_autostartDir + QLatin1Char('/') + autostartFileName());
}

void Preferences::setTrayAutostart(bool on)
{
    if (m_autostartDir.isEmpty() || on == trayAutostart()) {
        return;
    }
    const QString path = m_autostartDir + QLatin1Char('/') + autostartFileName();
    if (on) {
        QDir().mkpath(m_autostartDir);
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            f.write("[Desktop Entry]\n"
                    "Type=Application\n"
                    "Name=Wrangler update counter\n"
                    "Comment=Shows how many updates are waiting; never installs anything by itself\n"
                    "Exec=wrangler --tray\n"
                    "Icon=net.tonyayre.wrangler\n"
                    "Terminal=false\n"
                    "X-KDE-autostart-after=panel\n");
            f.commit();
        }
    } else {
        QFile::remove(path);
    }
    Q_EMIT changed();
}

void Preferences::setShowSuggestions(bool v)
{
    if (m_suggest == v) {
        return;
    }
    m_suggest = v;
    save();
    Q_EMIT changed();
}

void Preferences::setBrowseTiles(bool v)
{
    if (m_tiles == v) {
        return;
    }
    m_tiles = v;
    save();
    Q_EMIT changed();
}

void Preferences::setBrowsePageSize(int n)
{
    if (!pageSizes().contains(n) || n == m_pageSize) {
        return;
    }
    m_pageSize = n;
    save();
    Q_EMIT changed();
}

void Preferences::setGameFolders(const QStringList &folders)
{
    // Absolute paths only, each once, in the order given.
    QStringList clean;
    for (const QString &f : folders) {
        const QString path = QDir::cleanPath(f);
        if (QDir::isAbsolutePath(path) && !clean.contains(path)) {
            clean << path;
        }
    }
    if (clean == m_gameFolders) {
        return;
    }
    m_gameFolders = clean;
    save();
    Q_EMIT changed();
}

void Preferences::setUpdateCheckHours(int h)
{
    m_checkHours = qBound(1, h, 168);
    save();
    Q_EMIT changed();
}

void Preferences::setRefreshPolicy(const QString &p)
{
    m_refresh = (p == QLatin1String("launch") || p == QLatin1String("manual")) ? p : QStringLiteral("daily");
    save();
    Q_EMIT changed();
}

QList<Source> Preferences::orderFor(const QStringList &categories) const
{
    QStringList names = m_order;
    for (const QString &c : categories) {
        if (m_categoryOrder.contains(c)) {
            names = m_categoryOrder.value(c);
            break;
        }
    }
    QList<Source> out;
    for (const QString &n : names) {
        Source s;
        if (fromName(n, &s)) {
            out << s;
        }
    }
    return out;
}

void Preferences::setSteamLibrary(bool v)
{
    if (m_steam == v) {
        return;
    }
    m_steam = v;
    save();
    Q_EMIT changed();
}

void Preferences::setFetchScreenshots(bool v)
{
    if (m_screenshots == v) {
        return;
    }
    m_screenshots = v;
    save();
    Q_EMIT changed();
}

void Preferences::setProtonDb(bool v)
{
    if (m_protonDb == v) {
        return;
    }
    m_protonDb = v;
    save();
    Q_EMIT changed();
}

void Preferences::setSteamStore(bool v)
{
    if (m_steamStore == v) {
        return;
    }
    m_steamStore = v;
    save();
    Q_EMIT changed();
}

quint32 Preferences::sourceMask() const
{
    quint32 mask = 0;
    for (const QString &n : m_enabled) {
        Source s;
        if (fromName(n, &s)) {
            mask |= 1u << int(s);
        }
    }
    if (m_aur) {
        mask |= 1u << int(Source::Aur); // a source of its own: it is only searched when the user has switched it on
    }
    if (m_steam) {
        mask |= 1u << int(Source::Game); // likewise: Steam's library, switched separately from the package sources
    }
    return mask;
}

Matcher::Overrides Preferences::matchOverrides() const
{
    Matcher::Overrides o;
    for (const QString &k : m_split) {
        o.split.insert(k);
    }
    for (const QString &m : m_merge) {
        const QStringList p = m.split(QLatin1Char('|'));
        if (p.size() == 2) {
            o.merge.append({p[0], p[1]});
        }
    }
    return o;
}

void Preferences::splitEntry(const QString &key)
{
    if (!m_split.contains(key)) {
        m_split << key;
    }
    // A split undoes any earlier merge involving this entry.
    m_merge.removeIf([&](const QString &m) { return m.split(QLatin1Char('|')).contains(key); });
    save();
    Q_EMIT changed();
}

void Preferences::mergeEntries(const QString &a, const QString &b)
{
    m_split.removeAll(a);
    m_split.removeAll(b);
    const QString m = a + QLatin1Char('|') + b;
    if (!m_merge.contains(m)) {
        m_merge << m;
    }
    save();
    Q_EMIT changed();
}

void Preferences::setKept(const QString &key, bool kept)
{
    if (key.isEmpty() || kept == m_keptSources.contains(key)) {
        return;
    }
    if (kept) {
        m_keptSources << key;
    } else {
        m_keptSources.removeAll(key);
    }
    save();
    Q_EMIT changed();
}

bool Preferences::hasCategoryOrder(const QStringList &categories) const
{
    for (const QString &c : categories) {
        if (m_categoryOrder.contains(c)) {
            return true;
        }
    }
    return false;
}

void Preferences::resetMatching()
{
    m_split.clear();
    m_merge.clear();
    save();
    Q_EMIT changed();
}
} // namespace Wrangler

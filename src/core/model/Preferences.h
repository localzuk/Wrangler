// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/Matcher.h"
#include "model/Types.h"

#include <QObject>
#include <QStringList>
#include <QVariantMap>

namespace Wrangler
{
// What the user wants Wrangler to prefer and allow. Stored in the same INI file as the other settings, so a person can
// read and edit it. Every change is saved at once.
class Preferences : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList sourceOrder READ sourceOrder WRITE setSourceOrder NOTIFY changed)
    Q_PROPERTY(QVariantMap categoryOrders READ categoryOrders NOTIFY changed)
    Q_PROPERTY(QStringList enabledSources READ enabledSources WRITE setEnabledSources NOTIFY changed)
    Q_PROPERTY(bool allowSnapStore READ allowSnapStore WRITE setAllowSnapStore NOTIFY changed)
    Q_PROPERTY(bool includeAur READ includeAur WRITE setIncludeAur NOTIFY changed)
    Q_PROPERTY(bool appImageHub READ appImageHub WRITE setAppImageHub NOTIFY changed)
    Q_PROPERTY(bool showRatings READ showRatings WRITE setShowRatings NOTIFY changed)
    Q_PROPERTY(bool steamLibrary READ steamLibrary WRITE setSteamLibrary NOTIFY changed)
    Q_PROPERTY(bool steamStore READ steamStore WRITE setSteamStore NOTIFY changed)
    Q_PROPERTY(bool protonDb READ protonDb WRITE setProtonDb NOTIFY changed)
    Q_PROPERTY(bool fetchScreenshots READ fetchScreenshots WRITE setFetchScreenshots NOTIFY changed)
    Q_PROPERTY(bool checkNews READ checkNews WRITE setCheckNews NOTIFY changed)
    Q_PROPERTY(bool trayEnabled READ trayEnabled WRITE setTrayEnabled NOTIFY changed)
    Q_PROPERTY(int browsePageSize READ browsePageSize WRITE setBrowsePageSize NOTIFY changed)
    Q_PROPERTY(bool browseTiles READ browseTiles WRITE setBrowseTiles NOTIFY changed)
    Q_PROPERTY(bool showSuggestions READ showSuggestions WRITE setShowSuggestions NOTIFY changed)
    Q_PROPERTY(QStringList gameFolders READ gameFolders WRITE setGameFolders NOTIFY changed)
    Q_PROPERTY(bool trayAutostart READ trayAutostart WRITE setTrayAutostart NOTIFY changed)
    Q_PROPERTY(int updateCheckHours READ updateCheckHours WRITE setUpdateCheckHours NOTIFY changed)
    Q_PROPERTY(
        QString refreshPolicy READ refreshPolicy WRITE setRefreshPolicy NOTIFY changed) // launch | daily | manual
  public:
    explicit Preferences(const QString &file, QObject *parent = nullptr);

    // Source names as the UI shows them: Native, Flatpak, Snap, AppImage.
    static QStringList allSourceNames();
    static QString nameOf(Source s);
    static bool fromName(const QString &name, Source *out);

    QStringList sourceOrder() const { return m_order; }
    void setSourceOrder(const QStringList &order);
    QVariantMap categoryOrders() const;
    Q_INVOKABLE void setCategoryOrder(const QString &category, const QStringList &order);
    Q_INVOKABLE void clearCategoryOrder(const QString &category);
    QStringList enabledSources() const { return m_enabled; }
    void setEnabledSources(const QStringList &s);
    bool allowSnapStore() const { return m_allowSnap; }
    void setAllowSnapStore(bool v);
    bool includeAur() const { return m_aur; }
    void setIncludeAur(bool v);
    bool appImageHub() const { return m_hub; }
    void setAppImageHub(bool v);
    // Ratings and reviews are fetched from odrs.gnome.org (see catalog/Ratings.h).
    bool showRatings() const { return m_ratings; }
    // List the games in the Steam library on this machine under Browse. Read from Steam's own files; nothing is asked.
    bool steamLibrary() const { return m_steam; }
    void setSteamLibrary(bool v);
    // May the Steam store be asked for the descriptions of games on screen? It sees which games those are.
    bool steamStore() const { return m_steamStore; }
    void setSteamStore(bool v);
    // May protondb.com be asked for the ratings of Windows games on screen? It sees their Steam app ids.
    bool protonDb() const { return m_protonDb; }
    void setProtonDb(bool v);
    // May app pages download the screenshots AppStream lists (from Flathub's and the distribution's media servers)?
    bool fetchScreenshots() const { return m_screenshots; }
    void setFetchScreenshots(bool v);
    void setShowRatings(bool v);
    bool checkNews() const { return m_news; }
    void setCheckNews(bool v);
    bool trayEnabled() const { return m_tray; }
    void setTrayEnabled(bool v);
    // How many apps one page of a category shows in Browse: 50, 100 or 250.
    int browsePageSize() const { return m_pageSize; }
    void setBrowsePageSize(int n);
    // Browse shows apps as tiles rather than a list.
    bool browseTiles() const { return m_tiles; }
    void setBrowseTiles(bool v);
    // Suggested apps on the Overview. The editors' list is fetched from KDE about once a week while this is on.
    bool showSuggestions() const { return m_suggest; }
    void setShowSuggestions(bool v);
    static QList<int> pageSizes() { return {50, 100, 250}; }

    // Extra folders where Steam, Lutris or Heroic keep their files, for installs that are not in the usual places.
    QStringList gameFolders() const { return m_gameFolders; }
    void setGameFolders(const QStringList &folders);

    // Start the tray icon (wrangler --tray) when the user logs in: a desktop entry in the user's autostart folder. The
    // entry itself is the truth, so this also reflects one made or removed by hand. With no folder set (tests), it
    // does nothing.
    void setAutostartDir(const QString &dir) { m_autostartDir = dir; }
    bool trayAutostart() const;
    void setTrayAutostart(bool on);
    static QString autostartFileName() { return QStringLiteral("net.tonyayre.wrangler-tray.desktop"); }
    int updateCheckHours() const { return m_checkHours; }
    void setUpdateCheckHours(int h);
    QString refreshPolicy() const { return m_refresh; }
    void setRefreshPolicy(const QString &p);

    // The order to prefer for an app in these categories: the first matching per-category override, else the default.
    QList<Source> orderFor(const QStringList &categories) const;
    quint32 sourceMask() const;

    // Catalogue matching the user has corrected: "not the same app" and "same app".
    Matcher::Overrides matchOverrides() const;
    Q_INVOKABLE void splitEntry(const QString &entryKey);
    Q_INVOKABLE void mergeEntries(const QString &keyA, const QString &keyB);
    Q_INVOKABLE void resetMatching();

    // Apps the user chose to keep where they are, though a preferred source has them (Cleanup → Preferred sources).
    // Each is "<installed refKey>><target source name>", so a different preferred source asks again.
    QStringList keptSources() const { return m_keptSources; }
    void setKept(const QString &key, bool kept);
    // Is there a per-category order for an app in these categories (rather than the default order)?
    bool hasCategoryOrder(const QStringList &categories) const;

  Q_SIGNALS:
    void changed();

  private:
    void save() const;

    QString m_file;
    QString m_autostartDir;
    QStringList m_order, m_enabled;
    QHash<QString, QStringList> m_categoryOrder;
    bool m_allowSnap = true;
    bool m_aur = false; // the AUR sends search words to aur.archlinux.org and offers unreviewed recipes: opt-in
    bool m_hub = false; // the community catalogue is unverified, so it is opt-in
    bool m_ratings = true;
    bool m_steam = true;
    bool m_steamStore = true;
    bool m_protonDb = true;
    bool m_screenshots = true;
    bool m_tiles = false;
    bool m_suggest = true;
    QString m_refresh = QStringLiteral("daily");
    bool m_news = true; // reading the distribution news feeds, only when the Updates page asks
    bool m_tray = false;
    int m_checkHours = 6;
    QStringList m_gameFolders;
    int m_pageSize = 50;
    QStringList m_split;
    QStringList m_merge; // "a|b"
    QStringList m_keptSources;
};
} // namespace Wrangler

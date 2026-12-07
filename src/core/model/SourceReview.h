// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/CatalogTypes.h"
#include "catalog/Matcher.h"
#include "jobs/PendingWork.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

namespace Wrangler
{
class CatalogIndex;
class CatalogService;
class InstallController;
class ItemListModel;
class Preferences;
class SystemGraph;

// Finds an installed item from a catalogue entry: the same rules the install window uses to say "installed".
namespace InstalledLookup
{
// Built once per inventory: lookup key -> the installed item's refKey.
QHash<QString, QString> build(const SystemGraph &graph);
QString find(const QHash<QString, QString> &index, const CatalogEntry &entry);
} // namespace InstalledLookup

// Apps installed from a source the user ranks lower than one the app is also available from. Cleanup's "Preferred
// sources" lists them; the user marks each Replace or Keep, and the ones marked Replace are switched together with
// the same install-then-remove the install window's "Switch to" does.
namespace SourceAudit
{
struct Finding {
    QString installedKey; // refKey of the installed item
    QString name, icon, installedVersion;
    Source installedSource = Source::Native;
    CatalogEntry target;         // the copy to switch to, from the best-ranked source that has one
    CatalogEntry installedEntry; // the installed copy as the catalogue lists it, or as the item describes itself
    bool installedInCatalog = false;
    // Why the two count as the same app: "appstream" (same AppStream id), "launcher" (same desktop file), "name"
    // (only the names agree) or "catalogue" (the snap map, or a merge the user made).
    QString matchedBy;
    QString appKey;         // the catalogue app both belong to
    QStringList categories; // the app's, which chose the order below
    QList<Source> order;    // the order that applied (Settings, or a per-category override)
    bool categoryRule = false;
    bool installedSourceOff = false; // the installed copy's source is switched off in Settings
    double confidence = 1.0;         // below 1: matched by name only, "probably the same app"
    bool olderTarget = false;        // the target's version is lower than the installed one
    bool unknownVersion = false;     // the catalogue does not say which version the target is
    bool classic = false;            // a classic snap: not sandboxed
    bool unverified = false;         // AppImageHub: nobody checks it
    bool leftover = false;           // `target` is installed already: switching only removes this copy
};
struct Options {
    std::function<QList<Source>(const QStringList &categories)> orderFor; // the full ranking for an app
    std::function<bool(const QStringList &categories)> hasCategoryRule;
    quint32 enabledMask = 0xFFFF; // sources the user lets Wrangler show; only those are suggested
    Matcher::Overrides overrides;
    QHash<QString, QString> snapMap = Matcher::defaultSnapMap();
};
// Blocking: reads the catalogue index once or twice per installed app. Run it on a worker thread.
QList<Finding> scan(const SystemGraph &graph, const CatalogIndex &index, const Options &options);
// What Keep is remembered by: the item and the source it would move to, so a new preference asks again.
QString keepKey(const Finding &f);
} // namespace SourceAudit

class SourceReview : public QObject
{
    Q_OBJECT
    // [{key, name, icon, from, fromName, to, toName, installedVersion, targetVersion, notes:[..], choice, kept,
    //   uncertain, classic, unverified, older, orderText}]
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(bool scanned READ scanned NOTIFY itemsChanged)
    Q_PROPERTY(bool catalogReady READ catalogReady NOTIFY catalogChanged)
    Q_PROPERTY(int replaceCount READ replaceCount NOTIFY itemsChanged)
    // The plan for the ones marked Replace, while it is being worked out and once it is: see InstallController.
    Q_PROPERTY(QVariantMap plan READ plan NOTIFY planChanged)
    Q_PROPERTY(bool planning READ planning NOTIFY planChanged)
    Q_PROPERTY(bool dryRun READ dryRun CONSTANT)
    // The comparison page for one item (see compare): both copies side by side, and what switching would do.
    Q_PROPERTY(QVariantMap comparison READ comparison NOTIFY comparisonChanged)
  public:
    SourceReview(CatalogService *catalog, ItemListModel *inventory, Preferences *prefs, InstallController *installer,
                 QObject *parent = nullptr);

    QVariantList items() const { return m_items; }
    bool scanning() const { return m_scanning || m_waiting; } // or waiting for the inventory
    bool scanned() const { return m_scanned; }
    bool catalogReady() const;
    int replaceCount() const;
    QVariantMap plan() const { return m_plan; }
    QVariantMap comparison() const { return m_compare; }
    bool planning() const { return m_planning; }
    bool dryRun() const;

    Q_INVOKABLE void scan();
    // "replace" or "keep". Keep is remembered (Settings file) so the next scan does not ask again; Replace forgets it.
    Q_INVOKABLE void setChoice(const QString &key, const QString &choice);
    Q_INVOKABLE void setAll(const QString &choice);
    // Fills `comparison` for one listed item: {key, name, choice, matchedBy, matchText, old: {..}, new: {..},
    // rows: [{label, old, new, state: same|differs|missing}], descriptions, plan, planLoaded, removal}. The AppStream
    // details and the install plan arrive a moment later.
    Q_INVOKABLE void compare(const QString &key);
    // Works out what switching every item marked Replace would do; the answer arrives in `plan`.
    Q_INVOKABLE void review();
    // Whether files no package owns that are in the way of this item's new copy may be moved aside (to
    // /var/lib/wrangler/set-aside). Plans again.
    Q_INVOKABLE void setSetAside(const QString &key, bool on);
    // Queues the switches the last review planned. `acceptClassic` must be true when it listed a classic snap.
    // Returns the id of the first task queued (0: nothing queued).
    Q_INVOKABLE int replace(bool acceptClassic);

  Q_SIGNALS:
    void itemsChanged();
    void scanningChanged();
    void catalogChanged();
    void planChanged();
    void comparisonChanged();

  private:
    void apply(const QList<SourceAudit::Finding> &found);
    QVariantMap toMap(const SourceAudit::Finding &f, const QString &choice) const;
    QString defaultChoice(const SourceAudit::Finding &f) const;
    const SourceAudit::Finding *finding(const QString &key) const;
    void buildCompareRows();

    CatalogService *m_catalog;
    ItemListModel *m_inventory;
    Preferences *m_prefs;
    InstallController *m_installer;
    QList<SourceAudit::Finding> m_found;
    QHash<QString, QString> m_choice; // installedKey -> "replace" | "keep", for this session's clicks
    QSet<QString> m_setAside;         // installedKeys whose files in the way may be moved (this session only)
    QVariantList m_items;
    QVariantMap m_plan;
    bool m_scanning = false, m_scanned = false, m_planning = false, m_rescan = false;
    bool m_waiting = false; // asked to scan before the inventory was read
    int m_planGeneration = 0;
    QVariantMap m_compare;
    int m_compareGeneration = 0;

  private:
    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

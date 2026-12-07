// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard

Kirigami.ApplicationWindow {
    id: root

    required property QtObject inventory
    required property QtObject filtered
    property string startup: ""
    required property QtObject appImages
    required property QtObject removal
    required property QtObject installer
    required property QtObject sourceReview
    required property QtObject updates
    required property QtObject history
    required property QtObject jobs
    required property QtObject sourceSetup
    required property QtObject gamesModel
    required property QtObject containerModel
    required property QtObject unmanagedModel
    required property QtObject appDetails
    required property QtObject protonDb
    property string openAppImage: ""

    title: i18n("Wrangler")
    width: Kirigami.Units.gridUnit * 55
    height: Kirigami.Units.gridUnit * 35

    property string currentPage: "installed"
    // What the Map is told to leave out, kept here so it survives leaving the page and coming back.
    property var mapHiddenSources: []
    property var mapHiddenCategories: []
    property bool mapBalanced: true

    function showPage(page: string, component: Component): void {
        if (currentPage === page && pageStack.depth > 0) {
            // Choosing the page you are on takes you back to its top level (out of a zoomed map, an opened app...).
            while (pageStack.depth > 1) {
                pageStack.pop();
            }
            return;
        }
        currentPage = page;
        pageStack.clear();
        pageStack.push(component);
    }

    // Zoomed Map pages stay in the stack under an opened app, so Back returns to exactly where you were; only other
    // app pages are dropped, so following links between apps does not pile up.
    function openDetail(refKey: string, tab: int, autoRemove: bool): void {
        while (pageStack.depth > 1 && pageStack.currentItem && pageStack.currentItem.refKey !== undefined) {
            pageStack.pop();
        }
        pageStack.push(detailPage, {refKey: refKey, initialTab: tab ?? 0, autoRemove: autoRemove ?? false});
    }

    // Follow a task that was just started. This replaces the page it was started from, which the task may remove
    // (an app's own page, once the app is gone), so nobody is left looking at something that no longer exists.
    function showJob(id: int): void {
        if (id <= 0) {
            return;
        }
        currentPage = "job";
        pageStack.clear();
        pageStack.push(jobPage, {jobId: id});
    }

    function showActivity(): void {
        showPage("activity", activityPage);
    }

    function pushMap(names): void {
        const cur = pageStack.currentItem;
        pageStack.push(mapPage, {startFocus: names, startMode: cur.currentMode ?? 0, appsOnly: cur.appsOnly ?? true});
    }

    // Open the chooser for the best match of `name`: how "review and update" for an AUR package gets to its recipe.
    function openChooser(name: string): void {
        showPage("browse", browsePage);
        installer.search(name);
        const once = () => { installer.resultsChanged.disconnect(once); Qt.callLater(() => pageStack.currentItem.chooseFirst()); };
        installer.resultsChanged.connect(once);
    }

    // The updates list is checked again every time it is opened: a plan made a while ago can name package versions
    // the mirrors no longer have, and the update then fails. A new page checks on its own; one already open is told to.
    function openUpdates(): void {
        const already = currentPage === "updates" && pageStack.depth > 0;
        showPage("updates", updatesPage);
        if (already && !updates.checking) updates.check();
    }

    // Called by the tray icon.
    function showUpdates(): void {
        openUpdates();
        root.show();
        root.raise();
        root.requestActivate();
    }

    // --page support, used for screenshots and quick navigation while developing.
    function applyStartup(): void {
        const [kind, name] = startup.split(":");
        if (kind === "overview") showPage("overview", overviewPage);
        else if (kind === "map") {
            showPage("map", mapPage);
            // map:Native/Utilities opens already zoomed in, as clicking through would
            if (name) { const parts = name.split("/"); for (let i = 1; i <= parts.length; ++i) pushMap(parts.slice(0, i)); }
        }
        else if (kind === "appimages") showPage("appimages", appImagesPage);
        else if (kind === "compare") { showPage("cleanup", cleanupPage); pageStack.currentItem.compareByName(name ?? ""); }
        else if (kind === "cleanup") { showPage("cleanup", cleanupPage); if (name === "sources") pageStack.currentItem.currentTab = 1; }
        else if (kind === "updates") openUpdates();
        else if (kind === "history") showPage("activity", activityPage);
        else if (kind === "browse" || kind === "choose") {
            showPage("browse", browsePage);
            if (name) {
                installer.search(name);
                if (kind === "choose") {
                    const once = () => { installer.resultsChanged.disconnect(once); Qt.callLater(() => pageStack.currentItem.chooseFirst()); };
                    installer.resultsChanged.connect(once);
                }
            }
        }
        else if (kind === "category") {
            showPage("browse", browsePage);
            // The categories arrive once the catalogue has been looked at (off the UI thread).
            const page = pageStack.currentItem;
            const open = () => {
                const c = installer.categories().find(x => x.key === name);
                if (c) page.openCategory(c.key, c.name);
                return c !== undefined || installer.indexKnown;
            };
            if (!open()) {
                const once = () => { if (open()) installer.indexChanged.disconnect(once); };
                installer.indexChanged.connect(once);
            }
        }
        else if (kind === "settings") showPage("settings", settingsPage);
        else if (kind === "about") showPage("about", aboutPage);
        else if (kind === "sources") showPage("sources", sourcesPage);
        else if (kind === "job") showJob(parseInt(name));
        else if (kind === "games") { filtered.sourceMask = 1 << 5; filtered.sortMode = 1; showPage("installed", installedPage); }
        else if (kind === "map-nogames") { mapHiddenSources = ["5"]; showPage("map", mapPage); }
        else if (kind === "runtimes") { filtered.runtimesOnly = true; filtered.sortMode = 1; showPage("installed", installedPage); }
        else if (kind === "activity") showPage("activity", activityPage);
        else if (kind === "detail" || kind === "deps" || kind === "why" || kind === "remove") {
            const key = inventory.findKeyByName(name ?? "");
            if (key !== "") openDetail(key, kind === "deps" ? 1 : kind === "why" ? 2 : 0, kind === "remove");
        }
    }
    Connections {
        target: root.inventory
        function onGraphChanged() { if (root.startup !== "") root.applyStartup(); }
    }
    Component.onCompleted: {
        if (startup !== "" && inventory.count > 0) Qt.callLater(applyStartup);
        if (openAppImage !== "") importPrompt.open();
        else if (["appimages", "cleanup", "compare", "activity", "browse", "category", "settings", "about", "sources", "games", "runtimes", "map-nogames", "job", "choose", "updates", "history"].indexOf(startup.split(":")[0]) >= 0) Qt.callLater(applyStartup);
    }

    // The service menu / MIME handler starts us with `--appimage <file>`.
    Kirigami.PromptDialog {
        id: importPrompt
        title: i18n("AppImage")
        subtitle: i18n("%1 is an AppImage. Run it once, or import it into your library and add it to the application menu?", root.openAppImage.split("/").pop())
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                text: i18n("Run once")
                icon.name: "media-playback-start"
                onTriggered: { root.appImages.runOnce(root.openAppImage); importPrompt.close(); }
            },
            Kirigami.Action {
                text: i18n("Import and add to menu")
                icon.name: "list-add"
                onTriggered: { root.appImages.importAndAddToMenu(root.openAppImage); importPrompt.close(); root.showPage("appimages", appImagesPage); }
            },
            Kirigami.Action {
                text: i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: importPrompt.close()
            }
        ]
    }

    Connections {
        target: root.appImages
        function onOperationFinished(op, ok, message, path) {
            root.showPassiveNotification(message);
        }
    }

    // Short messages from the controllers ("the old copy was left in place", "Steam is not installed"...).
    Connections { target: root.installer; function onNotice(message) { root.showPassiveNotification(message); } }
    Connections { target: root.updates; function onNotice(message) { root.showPassiveNotification(message); } }
    Connections { target: root.sourceSetup; function onNotice(message) { root.showPassiveNotification(message); } }
    Connections { target: root.gamesModel; function onNotice(message) { root.showPassiveNotification(message); } }
    Connections { target: root.containerModel; function onNotice(message) { root.showPassiveNotification(message); } }
    Connections { target: root.unmanagedModel; function onNotice(message) { root.showPassiveNotification(message); } }

    Component {
        id: overviewPage
        OverviewPage {
            inventory: root.inventory
            installer: root.installer
            removal: root.removal
            onShowTopGames: {
                root.installer.setFilter(0, "", 0, 2); // best rated first
                root.showPage("browse", browsePage);
                const games = root.installer.categories().find(c => c.key === "games");
                if (games) root.pageStack.currentItem.openCategory(games.key, games.name);
            }
            onShowSource: source => {
                // Everything from this source, so the list matches what the bar counted.
                root.filtered.duplicatesOnly = false;
                root.filtered.orphansOnly = false;
                root.filtered.category = "";
                root.filtered.searchText = "";
                root.filtered.appsOnly = false;
                root.filtered.runtimesOnly = false;
                root.filtered.sourceMask = 1 << source;
                root.showPage("installed", installedPage);
            }
            onShowDuplicates: {
                root.filtered.sourceMask = 0xFFFF;
                root.filtered.duplicatesOnly = true;
                root.filtered.orphansOnly = false;
                root.filtered.category = "";
                root.showPage("installed", installedPage);
            }
            onShowOrphans: {
                root.filtered.sourceMask = 0xFFFF;
                root.filtered.duplicatesOnly = false;
                root.filtered.orphansOnly = true;
                root.filtered.category = "";
                root.showPage("installed", installedPage);
            }
        }
    }
    Component {
        id: installedPage
        InstalledPage {
            inventory: root.inventory
            filtered: root.filtered
            onOpenItem: refKey => root.openDetail(refKey, 0)
        }
    }
    Component {
        id: detailPage
        DetailPage {
            history: root.history
            removal: root.removal
            inventory: root.inventory
            onOpenItem: refKey => root.openDetail(refKey, 0)
        }
    }
    Component {
        id: mapPage
        MapPage {
            inventory: root.inventory
            balanced: root.mapBalanced
            onBalancedChosen: value => root.mapBalanced = value
            hiddenSources: root.mapHiddenSources
            hiddenCategories: root.mapHiddenCategories
            onHiddenChanged: (sources, categories) => { root.mapHiddenSources = sources; root.mapHiddenCategories = categories; }
            onOpenItem: refKey => root.openDetail(refKey, 0)
            onZoomInto: names => root.pushMap(names)
            onZoomOut: root.pageStack.pop()
        }
    }
    Component {
        id: appImagesPage
        AppImagesPage {
            appImages: root.appImages
        }
    }
    Component {
        id: browsePage
        BrowsePage {
            installer: root.installer
            inventory: root.inventory
            removal: root.removal
            onOpenSettings: root.showPage("settings", settingsPage)
        }
    }
    Component {
        id: sourcesPage
        SourcesPage {
            setup: root.sourceSetup
            jobs: root.jobs
            onFindInAur: pkg => root.openChooser(pkg)
            onSetupStarted: id => root.showJob(id)
        }
    }
    Component {
        id: aboutPage
        // Version, licence, authors, the libraries and programs Wrangler uses and the services it reads from, all from
        // the application's KAboutData.
        FormCard.AboutPage {}
    }
    Component {
        id: settingsPage
        SettingsPage {
            installer: root.installer
        }
    }
    Component {
        id: updatesPage
        UpdatesPage {
            updates: root.updates
            jobs: root.jobs
            onOpenAppImages: root.showPage("appimages", appImagesPage)
            onReviewAur: name => root.openChooser(name)
        }
    }
    Component {
        id: cleanupPage
        CleanupPage {
            inventory: root.inventory
            removal: root.removal
            sourceReview: root.sourceReview
            onOpenSettings: root.showPage("settings", settingsPage)
        }
    }
    Component {
        id: jobPage
        JobPage {
            jobs: root.jobs
            onDone: root.showPage("installed", installedPage)
            onOpenActivity: root.showPage("activity", activityPage)
        }
    }
    Component {
        id: activityPage
        ActivityPage {
            jobs: root.jobs
            history: root.history
        }
    }

    globalDrawer: Kirigami.GlobalDrawer {
        title: i18n("Wrangler")
        titleIcon: "net.tonyayre.wrangler"
        isMenu: false
        collapsible: true
        modal: !root.wideScreen

        // Dry-run is a mode of the whole app, so it is announced in the sidebar, which is always visible, rather than
        // in a window footer (which Kirigami does not stretch across a docked sidebar).
        footer: RowLayout {
            visible: root.removal.dryRun
            spacing: Kirigami.Units.smallSpacing
            // A fixed width: the text wraps instead of widening the sidebar.
            implicitWidth: Kirigami.Units.gridUnit * 10
            Layout.margins: Kirigami.Units.smallSpacing
            Kirigami.Icon {
                source: "dialog-information"
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                Layout.alignment: Qt.AlignTop
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                wrapMode: Text.Wrap
                font: Kirigami.Theme.smallFont
                text: i18n("Dry-run mode: removals and cleanups are only recorded, nothing on this system is changed.")
            }
        }

        actions: [
            Kirigami.Action {
                text: i18n("Overview")
                icon.name: "wrangler-overview"
                checked: root.currentPage === "overview"
                onTriggered: root.showPage("overview", overviewPage)
            },
            Kirigami.Action {
                text: i18n("Browse")
                icon.name: "edit-find"
                checked: root.currentPage === "browse"
                onTriggered: root.showPage("browse", browsePage)
            },
            Kirigami.Action {
                text: root.updates.updateCount > 0 ? i18n("Updates (%1)", root.updates.updateCount) : i18n("Updates")
                icon.name: "wrangler-updates"
                checked: root.currentPage === "updates"
                onTriggered: root.openUpdates()
            },
            Kirigami.Action {
                text: i18n("Installed")
                icon.name: "wrangler-installed"
                checked: root.currentPage === "installed"
                onTriggered: root.showPage("installed", installedPage)
            },
            Kirigami.Action {
                text: i18n("Map")
                icon.name: "wrangler-map"
                checked: root.currentPage === "map"
                onTriggered: root.showPage("map", mapPage)
            },
            Kirigami.Action {
                text: i18n("AppImages")
                icon.name: "wrangler-appimages"
                checked: root.currentPage === "appimages"
                onTriggered: root.showPage("appimages", appImagesPage)
            },
            Kirigami.Action {
                text: i18n("Cleanup")
                icon.name: "edit-clear-all"
                checked: root.currentPage === "cleanup"
                onTriggered: root.showPage("cleanup", cleanupPage)
            },
            Kirigami.Action {
                text: i18n("Get more sources")
                icon.name: "list-add"
                checked: root.currentPage === "sources"
                onTriggered: root.showPage("sources", sourcesPage)
            },
            Kirigami.Action {
                text: i18n("Settings")
                icon.name: "configure"
                checked: root.currentPage === "settings"
                onTriggered: root.showPage("settings", settingsPage)
            },
            Kirigami.Action {
                text: root.jobs.activeCount > 0 ? i18n("Activity (%1)", root.jobs.activeCount) : i18n("Activity")
                icon.name: "view-history"
                checked: root.currentPage === "activity"
                onTriggered: root.showPage("activity", activityPage)
            },
            Kirigami.Action {
                text: i18n("About Wrangler")
                icon.name: "help-about"
                checked: root.currentPage === "about"
                onTriggered: root.showPage("about", aboutPage)
            }
        ]
    }

    pageStack.columnView.columnResizeMode: Kirigami.ColumnView.SingleColumn
    pageStack.initialPage: installedPage
}

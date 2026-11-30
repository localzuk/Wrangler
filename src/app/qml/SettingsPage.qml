// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ScrollablePage {
    id: page

    required property QtObject installer
    readonly property QtObject prefs: installer.preferences

    title: i18n("Settings")

    readonly property var categories: ["Internet", "Office", "Graphics", "Multimedia", "Games", "Development", "Education", "Science", "Utilities", "System Tools"]
    property string editCategory: categories[2]
    property var editOrder: ["Native", "Flatpak", "Snap", "AppImage"]

    function move(list, index, delta) {
        const l = list.slice();
        const j = index + delta;
        if (j < 0 || j >= l.length) return l;
        [l[index], l[j]] = [l[j], l[index]];
        return l;
    }
    function resetEditor() {
        editOrder = (prefs.categoryOrders[editCategory] ?? prefs.sourceOrder).slice();
    }
    Component.onCompleted: resetEditor()
    onEditCategoryChanged: resetEditor()

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        // ---- which source to prefer
        Kirigami.Heading { level: 2; text: i18n("Where apps come from") }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7
            text: i18n("When an app is available from several sources, the first one here is marked as your preference. You always choose before anything is installed.")
        }
        Repeater {
            model: page.prefs.sourceOrder
            delegate: RowLayout {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                QQC2.Label { text: (index + 1) + "." ; Layout.preferredWidth: Kirigami.Units.gridUnit }
                QQC2.Label { text: modelData; Layout.fillWidth: true }
                QQC2.ToolButton { icon.name: "go-up"; Accessible.name: i18n("Move %1 up", modelData); enabled: index > 0; onClicked: page.prefs.sourceOrder = page.move(page.prefs.sourceOrder, index, -1) }
                QQC2.ToolButton { icon.name: "go-down"; Accessible.name: i18n("Move %1 down", modelData); enabled: index < 3; onClicked: page.prefs.sourceOrder = page.move(page.prefs.sourceOrder, index, 1) }
            }
        }

        Kirigami.Heading { level: 3; text: i18n("Different order for a kind of app") }
        RowLayout {
            QQC2.ComboBox { Accessible.name: i18n("Kind of app"); model: page.categories; currentIndex: page.categories.indexOf(page.editCategory); onActivated: index => page.editCategory = page.categories[index] }
            Item { Layout.fillWidth: true }
        }
        Repeater {
            model: page.editOrder
            delegate: RowLayout {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                QQC2.Label { text: (index + 1) + "." ; Layout.preferredWidth: Kirigami.Units.gridUnit }
                QQC2.Label { text: modelData; Layout.fillWidth: true }
                QQC2.ToolButton { icon.name: "go-up"; Accessible.name: i18n("Move %1 up", modelData); enabled: index > 0; onClicked: page.editOrder = page.move(page.editOrder, index, -1) }
                QQC2.ToolButton { icon.name: "go-down"; Accessible.name: i18n("Move %1 down", modelData); enabled: index < 3; onClicked: page.editOrder = page.move(page.editOrder, index, 1) }
            }
        }
        RowLayout {
            QQC2.Button { text: i18n("Use this order for %1", page.editCategory); icon.name: "dialog-ok-apply"; onClicked: page.prefs.setCategoryOrder(page.editCategory, page.editOrder) }
            QQC2.Button {
                text: i18n("Remove the override")
                enabled: page.prefs.categoryOrders[page.editCategory] !== undefined
                onClicked: { page.prefs.clearCategoryOrder(page.editCategory); page.resetEditor(); }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            visible: Object.keys(page.prefs.categoryOrders).length > 0
            text: i18n("Overrides: %1", Object.keys(page.prefs.categoryOrders).map(k => k + " → " + page.prefs.categoryOrders[k].join(", ")).join(" · "))
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // ---- which sources exist at all
        Kirigami.Heading { level: 2; text: i18n("Sources") }
        Repeater {
            model: ["Native", "Flatpak", "Snap", "AppImage"]
            delegate: QQC2.Switch {
                required property string modelData
                text: i18n("Show %1", modelData)
                checked: page.prefs.enabledSources.indexOf(modelData) >= 0
                onToggled: page.prefs.enabledSources = checked
                    ? page.prefs.enabledSources.concat([modelData])
                    : page.prefs.enabledSources.filter(s => s !== modelData)
            }
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // ---- privacy
        Kirigami.Heading { level: 2; text: i18n("Privacy") }
        QQC2.Switch {
            text: i18n("Ask the Snap store about what I search for")
            checked: page.prefs.allowSnapStore
            onToggled: page.prefs.allowSnapStore = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Snap results come from the store, so your search words are sent to it (through snapd). Without this, only snaps you searched for before are shown.")
        }
        QQC2.Switch {
            text: i18n("Include the AUR (Arch User Repository)")
            checked: page.prefs.includeAur
            onToggled: page.prefs.includeAur = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: page.installer.aurHelper() !== ""
                ? i18n("Searching sends your search words to aur.archlinux.org. AUR packages are built from recipes anyone can submit, so Wrangler shows you the recipe first and builds with %1 in a terminal you can see.", page.installer.aurHelper())
                : i18n("Searching sends your search words to aur.archlinux.org. Building needs an AUR helper (paru or yay), and neither is installed.")
        }
        QQC2.Switch {
            text: i18n("Show ratings and reviews")
            checked: page.prefs.showRatings
            onToggled: page.prefs.showRatings = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Ratings and reviews come from ODRS, the Open Desktop Ratings Service at odrs.gnome.org, which Flathub apps, GNOME Software and Discover use too. Wrangler downloads the whole ratings table about once a week, which says nothing about what you look at. Opening an app's install window asks ODRS for that app's reviews by its id, and nothing else. Reviews are written by anyone and are shown as plain text. Switch this off and Wrangler asks ODRS nothing.")
        }
        QQC2.Switch {
            text: i18n("Show screenshots of apps")
            checked: page.prefs.fetchScreenshots
            onToggled: page.prefs.fetchScreenshots = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("App pages and install windows show the screenshots listed in the app's AppStream data. The images are downloaded from the addresses given there when a page that shows them is open: Flathub's media server (dl.flathub.org) for Flatpak apps, and usually the makers' own websites for the rest. They are kept in Wrangler's cache folder. Those servers can see which apps you look at. Descriptions and links come with the catalogue and need no download. Switch this off and no screenshots are downloaded.")
        }
        QQC2.Switch {
            text: i18n("Suggest apps on the Overview")
            checked: page.prefs.showSuggestions
            onToggled: page.prefs.showSuggestions = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Popular, recent and highly rated apps are worked out on this computer. For the editors' choice, Wrangler downloads the list KDE publishes for Discover from autoconfig.kde.org about once a week.")
        }
        QQC2.Switch {
            text: i18n("List my Steam games in Browse")
            checked: page.prefs.steamLibrary
            onToggled: page.prefs.steamLibrary = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Read from the files Steam keeps on this computer, with no sign-in and nothing sent anywhere. It lists the games Steam has fetched library pictures for here, so one you have never seen in Steam on this computer can be missing. Installing opens Steam, which asks before downloading.")
        }
        QQC2.Switch {
            text: i18n("Get game descriptions from the Steam store")
            enabled: page.prefs.steamLibrary
            checked: page.prefs.steamStore
            onToggled: page.prefs.steamStore = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Descriptions Steam already saved on this computer are always used. For other games, Wrangler asks store.steampowered.com about each one as it comes on screen, without signing in or sending cookies, and remembers the answer. Steam can tell from this which games you looked at.")
        }
        QQC2.Switch {
            text: i18n("Show ProtonDB ratings for Windows games")
            checked: page.prefs.protonDb
            onToggled: page.prefs.protonDb = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("ProtonDB (protondb.com) collects players' reports on how Windows games run on Linux through Proton. For each installed game without a Linux version that Wrangler can match to a Steam game, it asks protondb.com for the game's rating by its Steam app id when the game comes on screen, without cookies, and remembers the answer for a week. ProtonDB can tell from this which games you have. Games with a Linux version are marked Native and nothing is asked. Switch this off and Wrangler asks ProtonDB nothing.")
        }
        QQC2.Switch {
            text: i18n("Include the AppImageHub community catalogue")
            checked: page.prefs.appImageHub
            onToggled: page.prefs.appImageHub = checked
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: true
            type: Kirigami.MessageType.Warning
            text: i18n("Community catalogue, unverified: nobody checks these apps. They are downloaded from the project's GitHub releases, shown with a checksum, and never run by Wrangler. Their icons are loaded from appimage.github.io, one at a time, as cards appear on screen.")
        }
        QQC2.Button {
            visible: page.prefs.appImageHub
            text: i18n("Update the community catalogue")
            icon.name: "view-refresh"
            onClicked: page.installer.updateCommunityCatalogue()
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // ---- updates
        Kirigami.Heading { level: 2; text: i18n("Updates") }
        QQC2.Switch {
            text: i18n("Read the Arch Linux and CachyOS news when I check for updates")
            checked: page.prefs.checkNews
            onToggled: page.prefs.checkNews = checked
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("This contacts archlinux.org and cachyos.org, only when you open or refresh the Updates page, so a post that needs manual intervention is not missed.")
        }
        QQC2.Switch {
            text: i18n("Show an update counter in the system tray")
            checked: page.prefs.trayEnabled
            onToggled: {
                page.prefs.trayEnabled = checked;
                // Turning the counter on also starts it at login, which is what it is for; the switch below undoes that.
                page.prefs.trayAutostart = checked;
            }
        }
        QQC2.Switch {
            enabled: page.prefs.trayEnabled
            text: i18n("Start the tray icon automatically when I log in")
            checked: page.prefs.trayAutostart
            onToggled: page.prefs.trayAutostart = checked
        }
        RowLayout {
            enabled: page.prefs.trayEnabled
            QQC2.Label { text: i18n("Look for updates every") }
            QQC2.SpinBox { Accessible.name: i18n("Hours between update checks"); from: 1; to: 168; value: page.prefs.updateCheckHours; onValueModified: page.prefs.updateCheckHours = value }
            QQC2.Label { text: i18n("hours") }
        }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("At login, only the icon starts (“wrangler --tray”), with no window until you open it. The icon appears the next time Wrangler starts. It only counts and tells you; it never installs anything.")
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // ---- game launchers kept somewhere unusual
        Kirigami.Heading { level: 2; text: i18n("Game launchers") }
        QQC2.Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
            text: i18n("Wrangler looks for Steam, Lutris, Heroic, CurseForge, Prism Launcher, Bottles and the itch.io app in their usual places, including the Flatpak and Snap copies and any moved XDG folders. CurseForge is found through its own settings, wherever you told it to keep Minecraft. If one keeps its files somewhere else, add that folder: a Steam folder or library (it has a “steamapps” folder), a Lutris data folder (it has “pga.db”), a Heroic config folder, the folder that holds CurseForge’s “minecraft” folder, Prism’s data folder, Bottles’ data folder, or itch’s settings folder.")
        }
        Repeater {
            model: page.prefs.gameFolders
            delegate: RowLayout {
                required property string modelData
                Layout.fillWidth: true
                QQC2.Label { Layout.fillWidth: true; text: modelData; elide: Text.ElideMiddle }
                QQC2.Label { opacity: 0.7; text: applicationWindow().gamesModel.describeFolder(modelData) || i18n("not found") }
                QQC2.ToolButton {
                    icon.name: "list-remove"
                    Accessible.name: i18n("Stop looking in %1", modelData)
                    onClicked: page.prefs.gameFolders = page.prefs.gameFolders.filter(f => f !== modelData)
                }
            }
        }
        QQC2.Button {
            text: i18n("Add a launcher folder…")
            icon.name: "list-add"
            onClicked: launcherFolderPicker.open()
        }
        FolderDialog {
            id: launcherFolderPicker
            title: i18n("Choose a game launcher folder")
            onAccepted: {
                const path = decodeURIComponent(selectedFolder.toString().replace(/^file:\/\//, ""));
                const what = applicationWindow().gamesModel.describeFolder(path);
                if (what === "") {
                    applicationWindow().showPassiveNotification(i18n("That folder does not look like a game launcher folder Wrangler knows (Steam, Lutris, Heroic, CurseForge, Prism, Bottles or itch)."));
                    return;
                }
                page.prefs.gameFolders = page.prefs.gameFolders.concat([path]);
                applicationWindow().showPassiveNotification(i18n("Added a %1 folder. Looking there now.", what));
            }
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // ---- the catalogue itself
        Kirigami.Heading { level: 2; text: i18n("Catalogue") }
        QQC2.Label { text: page.installer.indexInfo; opacity: 0.7 }
        RowLayout {
            QQC2.Label { text: i18n("Rebuild the catalogue") }
            QQC2.ComboBox {
                Accessible.name: i18n("When to rebuild the catalogue")
                model: [i18n("on launch"), i18n("daily"), i18n("only when I ask")]
                readonly property var values: ["launch", "daily", "manual"]
                currentIndex: values.indexOf(page.prefs.refreshPolicy)
                onActivated: index => page.prefs.refreshPolicy = values[index]
            }
            QQC2.Button { text: i18n("Rebuild now"); icon.name: "view-refresh"; enabled: !page.installer.indexBuilding; onClicked: page.installer.rebuildIndex() }
            QQC2.Button { text: i18n("Refresh package lists"); icon.name: "download"; onClicked: page.installer.refreshNativeDatabases()
                QQC2.ToolTip.text: i18n("Downloads fresh pacman databases. Installs always update the system together, so this never leaves it half-upgraded.")
                QQC2.ToolTip.visible: hovered }
        }
        QQC2.Button {
            text: i18n("Forget my matching corrections")
            onClicked: page.prefs.resetMatching()
        }
    }
}

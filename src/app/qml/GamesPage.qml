// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// What Steam, Lutris and Heroic have installed. Games and the runtimes behind them are separate lists. Changes are
// made in the launcher itself (Modify opens it), so the launcher's own records stay right.
Kirigami.Page {
    id: page

    required property QtObject games

    signal openSources()

    title: i18n("Games")
    padding: 0

    property string filterText: ""
    property var hiddenLaunchers: ({})    // launcher id -> true when its chip is switched off
    property int sortMode: 0              // 0 name, 1 size, 2 launcher

    Component.onCompleted: if (games.games.length === 0 && !games.scanning) games.refresh()
    actions: Kirigami.Action {
        text: i18n("Rescan")
        icon.name: "view-refresh"
        enabled: !page.games.scanning
        onTriggered: page.games.refresh()
    }

    function visibleOf(list) {
        const q = filterText.trim().toLowerCase();
        let out = list.filter(e => !hiddenLaunchers[e.launcher]
            && (q === "" || e.title.toLowerCase().indexOf(q) >= 0 || e.detail.toLowerCase().indexOf(q) >= 0));
        if (sortMode === 1) out = out.slice().sort((a, b) => b.size - a.size);
        else if (sortMode === 2) out = out.slice().sort((a, b) => a.launcherName.localeCompare(b.launcherName) || a.title.localeCompare(b.title));
        return out;
    }
    function total(list) { return list.reduce((s, e) => s + (e.size > 0 ? e.size : 0), 0); }

    header: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.margins: Kirigami.Units.smallSpacing
            Kirigami.SearchField {
                Layout.fillWidth: true
                placeholderText: i18n("Filter by name")
                onTextChanged: page.filterText = text
            }
            QQC2.ComboBox {
                Accessible.name: i18n("Sort by")
                model: [i18n("Name"), i18n("Size"), i18n("Launcher")]
                onActivated: index => page.sortMode = index
            }
        }
        RowLayout {
            Layout.leftMargin: Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            Repeater {
                model: page.games.launchers
                delegate: Kirigami.Chip {
                    required property var modelData
                    text: modelData.name + (modelData.installed ? "" : i18n(" (not installed)"))
                    checkable: true
                    closable: false
                    enabled: modelData.installed
                    checked: !page.hiddenLaunchers[modelData.id]
                    onToggled: { const h = Object.assign({}, page.hiddenLaunchers); h[modelData.id] = !checked; page.hiddenLaunchers = h; }
                }
            }
            Item { Layout.fillWidth: true }
            QQC2.Button {
                flat: true
                icon.name: "list-add"
                text: i18n("Get a launcher…")
                onClicked: page.openSources()
            }
        }
        Kirigami.Separator { Layout.fillWidth: true }
        QQC2.TabBar {
            id: tabs
            Layout.fillWidth: true
            QQC2.TabButton { text: i18n("Games (%1)", page.visibleOf(page.games.games).length) }
            QQC2.TabButton { text: i18n("Runtimes and tools (%1)", page.visibleOf(page.games.runtimes).length) }
        }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        Repeater {
            model: [false, true]
            delegate: ColumnLayout {
                id: tab
                required property bool modelData
                readonly property var rows: page.visibleOf(modelData ? page.games.runtimes : page.games.games)
                spacing: 0

                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.margins: Kirigami.Units.smallSpacing
                    wrapMode: Text.Wrap
                    opacity: 0.7
                    font: Kirigami.Theme.smallFont
                    text: tab.modelData
                        ? i18n("Proton, Wine and other builds the launchers keep to run games. They are not games. Some are shared, so removing one can stop a game from starting: use the launcher's own settings to manage them. %1 in total.", Qt.locale().formattedDataSize(page.total(tab.rows)))
                        : i18n("%1 in total. Wrangler shows these but does not change them: Modify opens the launcher that manages the game.", Qt.locale().formattedDataSize(page.total(tab.rows)))
                }
                ListView {
                    id: list
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: tab.rows
                    reuseItems: true
                    QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
                    delegate: QQC2.ItemDelegate {
                        id: row
                        required property var modelData
                        width: ListView.view.width
                        hoverEnabled: false
                        contentItem: RowLayout {
                            spacing: Kirigami.Units.largeSpacing
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                QQC2.Label { Layout.fillWidth: true; text: row.modelData.title; font.bold: true; elide: Text.ElideRight }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                    text: (row.modelData.detail ? row.modelData.detail + " · " : "") + (row.modelData.path || i18n("Location not recorded"))
                                }
                            }
                            QQC2.Label {
                                Layout.minimumWidth: Kirigami.Units.gridUnit * 5
                                horizontalAlignment: Text.AlignRight
                                text: row.modelData.sizeKnown ? Qt.locale().formattedDataSize(row.modelData.size) : (page.games.scanning ? i18n("measuring…") : i18n("unknown"))
                            }
                            SourceBadge { source: -1; text: row.modelData.launcherName }
                            QQC2.ToolButton {
                                icon.name: "document-open-folder"
                                enabled: row.modelData.path !== ""
                                Accessible.name: i18n("Show the folder")
                                QQC2.ToolTip.text: i18n("Show the folder")
                                QQC2.ToolTip.visible: hovered
                                onClicked: page.games.showFolder(row.modelData.path)
                            }
                            QQC2.Button {
                                icon.name: "configure"
                                text: i18n("Modify")
                                onClicked: page.games.modify(row.modelData.launcher, row.modelData.id, row.modelData.flatpak)
                                QQC2.ToolTip.text: row.modelData.launcher === "steam" && !row.modelData.runtime
                                    ? i18n("Opens this game's page in Steam: Properties and Uninstall are under the gear.")
                                    : i18n("Opens %1. Manage it there.", row.modelData.launcherName)
                                QQC2.ToolTip.visible: hovered
                            }
                        }
                    }

                    Kirigami.PlaceholderMessage {
                        anchors.centerIn: parent
                        width: parent.width - Kirigami.Units.gridUnit * 4
                        visible: list.count === 0
                        icon.name: "applications-games"
                        text: page.games.scanning ? i18n("Looking…")
                            : (page.games.launchers.some(l => l.installed) ? i18n("Nothing to show") : i18n("No game launchers found"))
                        explanation: page.games.scanning ? ""
                            : (page.games.launchers.some(l => l.installed)
                                ? (tab.modelData ? i18n("No runtimes or tools match.") : i18n("No installed games match. Check the launcher chips above."))
                                : i18n("Steam, Lutris and Heroic are not installed. Get one with “Get a launcher…”."))
                    }
                }
            }
        }
    }
}

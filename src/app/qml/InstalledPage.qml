// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject inventory
    required property QtObject filtered

    signal openItem(string refKey)

    title: i18n("Installed")
    padding: 0

    property bool gridMode: false
    property string firstUncategorised: ""
    function refreshUncategorised() { firstUncategorised = inventory.nextUncategorised(""); }
    property var stats: []
    function refreshStats() { stats = inventory.sourceStats(); refreshUncategorised(); }
    Component.onCompleted: refreshStats()
    Connections {
        target: page.inventory
        function onCountChanged() { page.refreshStats(); }
        function onOverridesChanged() { page.refreshUncategorised(); }
    }

    header: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing

            Kirigami.SearchField {
                Layout.fillWidth: true
                onTextChanged: page.filtered.searchText = text
            }
            QQC2.ComboBox {
                Accessible.name: i18n("Which items to list")
                model: [i18n("Apps"), i18n("Runtimes and tools"), i18n("Everything")]
                currentIndex: page.filtered.runtimesOnly ? 1 : (page.filtered.appsOnly ? 0 : 2)
                onActivated: index => {
                    page.filtered.runtimesOnly = index === 1;
                    page.filtered.appsOnly = index === 0;
                }
            }
            QQC2.ComboBox {
                Accessible.name: i18n("Sort order")
                model: [i18n("Sort: name"), i18n("Sort: size"), i18n("Sort: footprint")]
                currentIndex: page.filtered.sortMode
                onActivated: index => page.filtered.sortMode = index
                QQC2.ToolTip.text: i18n("Footprint is what removing the item would really free, including dependencies only it needs.")
                QQC2.ToolTip.visible: hovered
            }
            QQC2.ToolButton {
                icon.name: page.gridMode ? "view-list-details" : "view-list-icons"
                onClicked: page.gridMode = !page.gridMode
                QQC2.ToolTip.text: page.gridMode ? i18n("Show as table") : i18n("Show as grid")
                QQC2.ToolTip.visible: hovered
            }
        }
        Flow {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing
            Repeater {
                model: page.stats
                delegate: Kirigami.Chip {
                    required property var modelData
                    text: modelData.sourceName + "  " + (page.filtered.sourceCounts[modelData.source] ?? 0)
                    checkable: true
                    closable: false
                    checked: (page.filtered.sourceMask & (1 << modelData.source)) !== 0
                    onToggled: page.filtered.sourceMask = checked
                        ? (page.filtered.sourceMask | (1 << modelData.source))
                        : (page.filtered.sourceMask & ~(1 << modelData.source))
                }
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.filtered.sourceMask !== 0xFFFF
            type: Kirigami.MessageType.Information
            text: i18n("Showing only the sources ticked above.")
            actions: Kirigami.Action {
                text: i18n("Show all sources")
                icon.name: "edit-clear"
                onTriggered: page.filtered.sourceMask = 0xFFFF
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.filtered.duplicatesOnly
            type: Kirigami.MessageType.Warning
            text: i18n("Showing apps installed from more than one source. Open one to see the other copies, then remove all but the one you want to keep.")
            actions: Kirigami.Action {
                text: i18n("Show all")
                icon.name: "edit-clear"
                onTriggered: page.filtered.duplicatesOnly = false
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.filtered.orphansOnly
            type: Kirigami.MessageType.Warning
            text: i18n("Showing orphans: items nothing you chose needs.")
            actions: Kirigami.Action {
                text: i18n("Show all")
                icon.name: "edit-clear"
                onTriggered: page.filtered.orphansOnly = false
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.filtered.category === "Uncategorised" && page.firstUncategorised !== ""
            type: Kirigami.MessageType.Information
            text: i18n("These items didn't match any rule. Open one and choose a category; your choice is saved and applied immediately.")
            actions: Kirigami.Action {
                text: i18n("Start sorting")
                icon.name: "go-next"
                onTriggered: page.openItem(page.firstUncategorised)
            }
        }
        Kirigami.Separator { Layout.fillWidth: true }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // Category tree
        QQC2.ScrollView {
            Layout.fillHeight: true
            Layout.preferredWidth: Kirigami.Units.gridUnit * 13
            ListView {
                id: cats
                model: page.filtered.categories
                clip: true
                delegate: QQC2.ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    highlighted: page.filtered.category === modelData.name
                    onClicked: page.filtered.category = modelData.name
                    contentItem: RowLayout {
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: modelData.name === "" ? i18n("All") : modelData.name
                            elide: Text.ElideRight
                        }
                        QQC2.Label { text: modelData.count; opacity: 0.7 }
                    }
                }
            }
        }
        Kirigami.Separator { Layout.fillHeight: true }

        // Items
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            QQC2.ScrollView {
                anchors.fill: parent
                visible: !page.gridMode
                ListView {
                    id: list
                    model: page.filtered
                    clip: true
                    reuseItems: true
                    delegate: QQC2.ItemDelegate {
                        id: row
                        required property string name
                        required property string version
                        required property string summary
                        required property int source
                        required property string sourceName
                        required property string kindName
                        required property double installedSize
                        required property double exclusiveSize
                        required property bool orphan
                        required property bool duplicate
                        required property string duplicateNote
                        required property string refKey
                        required property string appIcon
                        required property int kind
                        required property string steamAppId
                        required property string gamePlatform

                        width: ListView.view.width
                        onClicked: page.openItem(refKey)
                        contentItem: RowLayout {
                            spacing: Kirigami.Units.largeSpacing
                            AppIcon { iconSource: row.appIcon; isApp: row.kind <= 1 }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: row.name + "  " + row.version
                                    elide: Text.ElideRight
                                    font.bold: true
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: row.summary
                                    elide: Text.ElideRight
                                    opacity: 0.7
                                }
                            }
                            Kirigami.Icon {
                                visible: row.duplicate
                                source: "dialog-warning"
                                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                QQC2.ToolTip.text: row.duplicateNote
                                QQC2.ToolTip.visible: dupHover.hovered
                                HoverHandler { id: dupHover }
                            }
                            // A Windows game's ProtonDB rating (asked once the row is on screen), or "Native".
                            ProtonBadge {
                                service: applicationWindow().protonDb
                                appid: row.source === 5 && row.kind !== 2 ? row.steamAppId : ""
                                platform: row.source === 5 && row.kind !== 2 ? row.gamePlatform : ""
                            }
                            QQC2.Label { text: row.kindName; opacity: 0.7 }
                            QQC2.ToolButton {
                                visible: row.source === 5
                                icon.name: "configure"
                                text: i18n("Modify")
                                display: QQC2.AbstractButton.TextBesideIcon
                                onClicked: {
                                    const d = page.inventory.details(row.refKey);
                                    applicationWindow().gamesModel.modify(d.launcher, d.gameId, d.launcherVariant ?? "");
                                }
                                QQC2.ToolTip.text: i18n("Opens the launcher that manages this")
                                QQC2.ToolTip.visible: hovered
                            }
                            Kirigami.Icon {
                                visible: row.orphan
                                source: "edit-delete-shred"
                                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                QQC2.ToolTip.text: i18n("Orphan: nothing you chose needs this")
                                QQC2.ToolTip.visible: orphHover.hovered
                                HoverHandler { id: orphHover }
                            }
                            QQC2.Label {
                                text: page.filtered.sortMode === 2
                                    ? i18n("frees %1", Qt.locale().formattedDataSize(row.exclusiveSize))
                                    : Qt.locale().formattedDataSize(row.installedSize)
                                Layout.minimumWidth: Kirigami.Units.gridUnit * 5
                                horizontalAlignment: Text.AlignRight
                            }
                            SourceBadge { source: row.source; text: row.sourceName }
                        }
                    }
                }
            }

            QQC2.ScrollView {
                anchors.fill: parent
                visible: page.gridMode
                GridView {
                    id: grid
                    model: page.filtered
                    clip: true
                    cellWidth: Kirigami.Units.gridUnit * 13
                    cellHeight: Kirigami.Units.gridUnit * 6
                    delegate: Item {
                        id: cell
                        required property string name
                        required property string version
                        required property string summary
                        required property int source
                        required property string sourceName
                        required property double installedSize
                        required property bool duplicate
                        required property string refKey
                        required property string appIcon
                        required property int kind
                        required property string steamAppId
                        required property string gamePlatform
                        width: grid.cellWidth
                        height: grid.cellHeight
                        Kirigami.AbstractCard {
                            anchors.fill: parent
                            anchors.margins: Kirigami.Units.smallSpacing
                            showClickFeedback: true
                            onClicked: page.openItem(cell.refKey)
                            contentItem: ColumnLayout {
                                spacing: Kirigami.Units.smallSpacing
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Kirigami.Units.smallSpacing
                                    AppIcon { iconSource: cell.appIcon; isApp: cell.kind <= 1; size: Kirigami.Units.iconSizes.smallMedium }
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        text: (cell.duplicate ? "⚠ " : "") + cell.name
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: cell.summary
                                    elide: Text.ElideRight
                                    opacity: 0.7
                                }
                                Item { Layout.fillHeight: true }
                                RowLayout {
                                    SourceBadge { source: cell.source; text: cell.sourceName }
                                    ProtonBadge {
                                        service: applicationWindow().protonDb
                                        appid: cell.source === 5 && cell.kind !== 2 ? cell.steamAppId : ""
                                        platform: cell.source === 5 && cell.kind !== 2 ? cell.gamePlatform : ""
                                    }
                                    Item { Layout.fillWidth: true }
                                    QQC2.Label { text: Qt.locale().formattedDataSize(cell.installedSize); opacity: 0.7 }
                                }
                            }
                        }
                    }
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: page.filtered.count === 0
                text: page.inventory.loading ? i18n("Reading what is installed…") : i18n("Nothing matches")
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: page.inventory.loading
                    running: visible
                    Accessible.name: i18n("Loading")
                }
            }
        }
    }
}

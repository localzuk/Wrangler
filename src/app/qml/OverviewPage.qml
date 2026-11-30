// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ScrollablePage {
    id: page

    required property QtObject inventory
    required property QtObject installer
    required property QtObject removal

    signal showOrphans()
    signal showDuplicates()
    signal showSource(int source)
    signal showTopGames()

    property int pointedAt: -1 // the source under the pointer, in the bar or the key
    function describe(s) {
        const share = totalSize > 0 ? s.size * 100 / totalSize : 0;
        return [i18n("%1: %2 on disk (%3)", s.sourceName, Qt.locale().formattedDataSize(s.size),
                     s.size > 0 && share < 1 ? i18n("under 1%") : i18n("%1%", Math.round(share))),
                i18np("%1 item", "%1 items", s.count),
                i18n("%1 chosen by you", s.explicitCount),
                i18n("%1 flagged as duplicates", s.duplicates)].join("\n");
    }

    title: i18n("Overview")

    property var stats: []
    property int duplicates: 0
    property int orphans: 0
    property double orphanSize: 0
    function refresh() {
        orphans = inventory.orphanCount();
        orphanSize = inventory.orphanSize();
        stats = inventory.sourceStats();
        duplicates = inventory.duplicateCount();
    }
    Component.onCompleted: { refresh(); installer.refreshShowcase(); }

    SourceChooserDialog {
        id: chooser
        installer: page.installer
        removal: page.removal
    }
    Connections {
        target: page.inventory
        function onCountChanged() { page.refresh(); }
        function onGraphChanged() { page.refresh(); }
    }

    readonly property int totalItems: stats.reduce((n, s) => n + s.count, 0)
    readonly property double totalSize: stats.reduce((n, s) => n + s.size, 0)

    // The first inventory is still being read: no numbers yet rather than a row of noughts.
    readonly property bool reading: inventory.loading && inventory.count === 0

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: page.reading
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing
                QQC2.BusyIndicator { running: page.reading; Accessible.name: i18n("Loading") }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: i18n("Reading what is installed from pacman, Flatpak, Snap, AppImages and game launchers…")
                }
            }
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: !page.reading
            contentItem: Flow { // wraps on a narrow window
                spacing: Kirigami.Units.gridUnit * 2
                ColumnLayout {
                    Kirigami.Heading { text: page.totalItems; level: 1 }
                    QQC2.Label { text: i18n("items installed"); opacity: 0.7 }
                }
                ColumnLayout {
                    Kirigami.Heading { text: Qt.locale().formattedDataSize(page.totalSize); level: 1 }
                    QQC2.Label { text: i18n("disk space used"); opacity: 0.7 }
                }
                ColumnLayout {
                    Kirigami.Heading { text: page.duplicates; level: 1 }
                    QQC2.Label { text: i18n("flagged duplicates"); opacity: 0.7 }
                }
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.orphans > 0
            type: Kirigami.MessageType.Warning
            text: i18n("%1 not needed by anything you chose (%2): orphaned packages, runtimes and bases.",
                       i18np("%1 item is", "%1 items are", page.orphans), Qt.locale().formattedDataSize(page.orphanSize))
            actions: Kirigami.Action {
                text: i18n("Review")
                icon.name: "wrangler-review"
                onTriggered: page.showOrphans()
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.duplicates > 0
            type: Kirigami.MessageType.Warning
            text: i18n("%1 installed more than once, from different sources. To clear one, open it and remove all but the copy you want to keep.",
                       i18np("%1 item is", "%1 items are", page.duplicates))
            actions: Kirigami.Action {
                text: i18n("Review")
                icon.name: "wrangler-review"
                onTriggered: page.showDuplicates()
            }
        }

        Kirigami.Heading {
            visible: page.stats.length > 0
            text: i18n("By source")
            level: 2
        }

        // One bar for the whole disk space, a colour per source. A segment or its entry in the key opens that list.
        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: page.stats.length > 0
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.largeSpacing

                Row {
                    id: bar
                    Layout.fillWidth: true
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 2
                    spacing: 2
                    // Every source keeps a width that can be seen and clicked; the rest is shared out by size.
                    readonly property real least: Kirigami.Units.largeSpacing
                    readonly property real shared: Math.max(0, width - spacing * (page.stats.length - 1) - least * page.stats.length)

                    Repeater {
                        model: page.stats
                        delegate: QQC2.AbstractButton {
                            id: segment
                            required property var modelData
                            width: bar.least + bar.shared * (page.totalSize > 0 ? modelData.size / page.totalSize : 1 / page.stats.length)
                            height: bar.height
                            hoverEnabled: true
                            Accessible.name: page.describe(modelData)
                            onClicked: page.showSource(modelData.source)
                            onHoveredChanged: page.pointedAt = hovered ? modelData.source : -1
                            background: Rectangle {
                                radius: Kirigami.Units.cornerRadius
                                color: SourceColors.source(segment.modelData.source)
                                opacity: page.pointedAt < 0 || page.pointedAt === segment.modelData.source || segment.visualFocus ? 1 : 0.45
                                border.width: segment.visualFocus ? 2 : 0
                                border.color: Kirigami.Theme.focusColor
                            }
                            QQC2.ToolTip.text: page.describe(modelData)
                            QQC2.ToolTip.visible: hovered || visualFocus
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                }

                // The key
                Flow {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: page.stats
                        delegate: QQC2.ItemDelegate {
                            id: entry
                            required property var modelData
                            highlighted: page.pointedAt === modelData.source
                            Accessible.name: page.describe(modelData)
                            onClicked: page.showSource(modelData.source)
                            onHoveredChanged: page.pointedAt = hovered ? modelData.source : -1
                            contentItem: RowLayout {
                                spacing: Kirigami.Units.smallSpacing
                                Rectangle {
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                    radius: Kirigami.Units.cornerRadius
                                    color: SourceColors.source(entry.modelData.source)
                                }
                                QQC2.Label { text: entry.modelData.sourceName; font.bold: true }
                                QQC2.Label { text: Qt.locale().formattedDataSize(entry.modelData.size); opacity: 0.7 }
                            }
                            QQC2.ToolTip.text: page.describe(modelData)
                            QQC2.ToolTip.visible: hovered || visualFocus
                        }
                    }
                }
            }
        }

        // Suggestions, in the manner of Discover's home page: one row of each kind, as many as fit.
        Repeater {
            model: page.installer.showcase
            delegate: ColumnLayout {
                id: section
                required property var modelData
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                RowLayout {
                    Layout.fillWidth: true
                    Kirigami.Heading { text: section.modelData.title; level: 2; Layout.fillWidth: true; wrapMode: Text.Wrap }
                    QQC2.ToolButton {
                        visible: section.modelData.key === "games"
                        text: i18n("See more games")
                        icon.name: "go-next"
                        onClicked: page.showTopGames()
                    }
                }
                GridLayout {
                    id: row
                    Layout.fillWidth: true
                    columns: Math.max(1, Math.floor((width + columnSpacing) / (Kirigami.Units.gridUnit * 14 + columnSpacing)))
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.largeSpacing
                    uniformCellWidths: true
                    // Two rows: enough to browse, without pushing the next heading off the page.
                    Repeater {
                        model: section.modelData.apps.slice(0, row.columns * 2)
                        delegate: SuggestionTile {
                            required property var modelData
                            app: modelData
                            ratings: page.installer.ratingsEnabled
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            onClicked: chooser.openFor(modelData)
                        }
                    }
                }
                QQC2.Label {
                    visible: section.modelData.key === "picks"
                    text: i18n("Chosen by KDE for Discover.")
                    opacity: 0.6
                    font: Kirigami.Theme.smallFont
                }
            }
        }
    }
}

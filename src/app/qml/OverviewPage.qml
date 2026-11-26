// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ScrollablePage {
    id: page

    required property QtObject inventory

    signal showOrphans()
    signal showDuplicates()
    signal showSource(int source)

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
    Component.onCompleted: refresh()
    Connections {
        target: page.inventory
        function onCountChanged() { page.refresh(); }
        function onGraphChanged() { page.refresh(); }
    }

    readonly property int totalItems: stats.reduce((n, s) => n + s.count, 0)
    readonly property double totalSize: stats.reduce((n, s) => n + s.size, 0)

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.AbstractCard {
            Layout.fillWidth: true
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
                icon.name: "view-list-details"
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
                icon.name: "view-list-details"
                onTriggered: page.showDuplicates()
            }
        }

        Kirigami.Heading {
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
    }
}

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
            contentItem: RowLayout {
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
                Item { Layout.fillWidth: true }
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

        Repeater {
            model: page.stats
            delegate: Kirigami.AbstractCard {
                id: card
                required property var modelData
                Layout.fillWidth: true
                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        SourceBadge {
                            source: card.modelData.source
                            text: card.modelData.sourceName
                        }
                        Item { Layout.fillWidth: true }
                        QQC2.Label {
                            text: i18np("%1 item", "%1 items", card.modelData.count)
                        }
                    }
                    // Size bar relative to the biggest source.
                    Rectangle {
                        Layout.fillWidth: true
                        height: Kirigami.Units.smallSpacing * 2
                        radius: height / 2
                        color: Kirigami.Theme.alternateBackgroundColor
                        Rectangle {
                            width: parent.width * (page.totalSize > 0 ? card.modelData.size / page.totalSize : 0)
                            height: parent.height
                            radius: height / 2
                            color: Kirigami.Theme.highlightColor
                        }
                    }
                    QQC2.Label {
                        text: i18n("%1 on disk · %2 chosen by you · %3 flagged as duplicates",
                                   Qt.locale().formattedDataSize(card.modelData.size),
                                   card.modelData.explicitCount,
                                   card.modelData.duplicates)
                        opacity: 0.7
                    }
                }
            }
        }
    }
}

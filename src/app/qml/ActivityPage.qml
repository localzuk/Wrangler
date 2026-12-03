// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject jobs
    required property QtObject history

    title: i18n("Activity")
    padding: 0

    actions: [
        Kirigami.Action {
            text: i18n("Clear finished")
            icon.name: "edit-clear-history"
            visible: tabs.currentIndex === 0
            onTriggered: page.jobs.clearFinished()
        },
        Kirigami.Action {
            text: i18n("Reload history")
            icon.name: "view-refresh"
            visible: tabs.currentIndex === 1
            onTriggered: page.history.reload()
        }
    ]
    Component.onCompleted: if (history.count === 0 && !history.loading) history.reload()

    header: QQC2.TabBar {
        id: tabs
        QQC2.TabButton { text: i18n("Wrangler tasks") }
        QQC2.TabButton { text: i18n("System history") }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        // ---- what Wrangler itself ran
        ListView {
            id: list
            model: NewestFirstModel { sourceModel: page.jobs }
            clip: true
            spacing: Kirigami.Units.smallSpacing
            // A task started while this page is open lands at the top: follow it there unless the reader has scrolled
            // down to look at something older.
            onCountChanged: if (atYBeginning || contentY - originY < Kirigami.Units.gridUnit * 4) positionViewAtBeginning()
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

            delegate: Kirigami.AbstractCard {
                id: card
                required property int jobId
                required property string title
                required property string sourceName
                required property int state
                required property string stateName
                required property int progress
                required property string started
                required property string finished
                required property string summary
                required property string log
                required property bool active
                property bool expanded: active

                width: ListView.view.width - Kirigami.Units.largeSpacing * 2
                x: Kirigami.Units.largeSpacing

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        Kirigami.Icon {
                            source: card.state === 2 ? "dialog-ok" : card.state === 3 ? "dialog-error" : card.state === 4 ? "dialog-cancel" : card.state === 1 ? "view-refresh" : "chronometer"
                            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            QQC2.Label { Layout.fillWidth: true; text: card.title; font.bold: true; elide: Text.ElideRight }
                            QQC2.Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                opacity: 0.7
                                font: Kirigami.Theme.smallFont
                                text: card.stateName + " · " + card.sourceName + (card.finished ? " · " + card.finished : card.started ? " · " + card.started : "") + (card.summary ? " · " + card.summary : "")
                            }
                        }
                        QQC2.Button { visible: card.active; text: i18n("Cancel"); icon.name: "dialog-cancel"; onClicked: page.jobs.cancel(card.jobId) }
                        QQC2.ToolButton { icon.name: card.expanded ? "arrow-up" : "arrow-down"; Accessible.name: card.expanded ? i18n("Hide the output") : i18n("Show the output"); onClicked: card.expanded = !card.expanded }
                    }
                    QQC2.ProgressBar { Layout.fillWidth: true; visible: card.state === 1; from: 0; to: 100; value: card.progress; indeterminate: card.progress <= 0 }
                    QQC2.TextArea {
                        Layout.fillWidth: true
                        visible: card.expanded && card.log.length > 0
                        readOnly: true
                        text: card.log
                        font.family: "monospace"
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        wrapMode: Text.WrapAnywhere
                        background: null
                    }
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                visible: list.count === 0
                icon.name: "view-history"
                text: i18n("Nothing has run yet")
                explanation: i18n("Removals, cleanups, installs and updates appear here with their output, and are kept between sessions.")
            }
        }

        // ---- everything that changed on the system, whoever did it
        ColumnLayout {
            spacing: 0
            RowLayout {
                Layout.margins: Kirigami.Units.smallSpacing
                Kirigami.SearchField { Layout.fillWidth: true; onTextChanged: page.history.text = text }
                QQC2.ComboBox {
                    Accessible.name: i18n("Kind of change")
                    model: [i18n("All changes"), i18n("Installed"), i18n("Upgraded"), i18n("Removed"), i18n("Downgraded")]
                    readonly property var values: ["", "install", "upgrade", "remove", "downgrade"]
                    onActivated: index => page.history.action = values[index]
                }
                Repeater {
                    model: [{ n: i18n("pacman"), s: 0 }, { n: i18n("Flatpak"), s: 2 }, { n: i18n("Snap"), s: 3 }]
                    delegate: Kirigami.Chip {
                        required property var modelData
                        text: modelData.n
                        checkable: true
                        closable: false
                        checked: (page.history.sourceMask & (1 << modelData.s)) !== 0
                        onToggled: page.history.sourceMask = checked ? (page.history.sourceMask | (1 << modelData.s)) : (page.history.sourceMask & ~(1 << modelData.s))
                    }
                }
            }
            Kirigami.Separator { Layout.fillWidth: true }
            QQC2.Label {
                Layout.margins: Kirigami.Units.smallSpacing
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18np("%1 change shown. Merged from pacman.log, Flatpak and snapd, including things done outside Wrangler.", "%1 changes shown. Merged from pacman.log, Flatpak and snapd, including things done outside Wrangler.", page.history.count)
            }
            ListView {
                id: hist
                Layout.fillWidth: true
                Layout.fillHeight: true
                model: page.history
                clip: true
                reuseItems: true
                QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
                delegate: QQC2.ItemDelegate {
                    required property string time
                    required property string name
                    required property string verb
                    required property string change
                    required property string detail
                    required property int source
                    required property string sourceName
                    width: ListView.view.width
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        Kirigami.Icon {
                            source: verb === "install" ? "list-add" : verb === "remove" ? "list-remove" : verb === "upgrade" ? "go-up" : verb === "downgrade" ? "go-down" : "view-refresh"
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        }
                        QQC2.Label { text: name; font.bold: true; Layout.preferredWidth: Kirigami.Units.gridUnit * 12; elide: Text.ElideRight }
                        QQC2.Label { Layout.fillWidth: true; text: change + (detail ? "   (" + detail + ")" : ""); elide: Text.ElideRight; opacity: 0.8 }
                        QQC2.Label { text: time; opacity: 0.6; font: Kirigami.Theme.smallFont }
                        SourceBadge { source: parent.parent.source; text: sourceName }
                    }
                }
                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    visible: hist.count === 0
                    text: page.history.loading ? i18n("Reading the logs…") : i18n("No changes match")
                }
            }
        }
    }
}

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import net.tonyayre.wrangler

Item {
    id: tab

    required property QtObject inventory
    required property string refKey

    signal openItem(string refKey)

    property bool listMode: false
    readonly property var centreDetails: inventory.details(graph.refKey)

    DependencyGraphModel {
        id: graph
        inventory: tab.inventory
        refKey: tab.refKey
    }
    // Follow the page when it moves to another item.
    onRefKeyChanged: graph.refKey = tab.refKey

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.largeSpacing

            QQC2.ComboBox {
                Accessible.name: i18n("Which dependencies to show")
                model: [i18n("What it needs"), i18n("What needs it"), i18n("Both")]
                currentIndex: graph.direction
                onActivated: index => graph.direction = index
            }
            RowLayout {
                QQC2.Label { text: i18n("Depth") }
                QQC2.SpinBox {
                    Accessible.name: i18n("How many levels to show")
                    from: 1; to: 4
                    value: graph.depth
                    onValueModified: graph.depth = value
                }
            }
            QQC2.CheckBox {
                text: i18n("Optional dependencies")
                checked: graph.includeOptional
                onToggled: graph.includeOptional = checked
            }
            Item { Layout.fillWidth: true }
            QQC2.Button {
                visible: graph.refKey !== tab.refKey
                text: i18n("Open %1", tab.centreDetails.name ?? "")
                icon.name: "go-jump"
                onClicked: tab.openItem(graph.refKey)
            }
            QQC2.Button {
                visible: graph.refKey !== tab.refKey
                text: i18n("Back")
                icon.name: "go-previous"
                onClicked: graph.refKey = tab.refKey
            }
            QQC2.ToolButton {
                icon.name: tab.listMode ? "view-process-tree" : "view-list-tree"
                text: tab.listMode ? i18n("Graph") : i18n("List")
                display: QQC2.AbstractButton.TextBesideIcon
                onClicked: tab.listMode = !tab.listMode
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: graph.message.length > 0
            type: Kirigami.MessageType.Information
            text: graph.message
        }
        QQC2.Label {
            Layout.margins: Kirigami.Units.smallSpacing
            opacity: 0.7
            text: i18n("Solid arrows: required. Dashed: optional. ★ chosen by you, ⚠ orphan. Click a node to centre on it, double-click to open it.")
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            visible: !tab.listMode && !graph.useList
        }
        Kirigami.Separator { Layout.fillWidth: true }

        GraphView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !tab.listMode && !graph.useList
            graphModel: graph
            onRecentre: key => graph.refKey = key
            onOpenItem: key => tab.openItem(key)
        }

        // List fallback: used when the graph is too big to draw, or by choice.
        QQC2.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: tab.listMode || graph.useList
            ListView {
                id: depList
                clip: true
                model: {
                    const key = graph.refKey;
                    const out = [];
                    if (graph.direction !== 1) {
                        for (const d of tab.inventory.dependenciesOf(key)) out.push(Object.assign({section: i18n("Needs")}, d));
                    }
                    if (graph.direction !== 0) {
                        for (const d of tab.inventory.dependentsOf(key)) out.push(Object.assign({section: i18n("Needed by")}, d));
                    }
                    return out;
                }
                section.property: "section"
                section.delegate: Kirigami.ListSectionHeader { text: section }
                delegate: QQC2.ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    onClicked: graph.refKey = modelData.key
                    onDoubleClicked: tab.openItem(modelData.key)
                    contentItem: RowLayout {
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: modelData.name + "  " + modelData.version + (modelData.label ? "   (" + modelData.label + ")" : "")
                            elide: Text.ElideRight
                        }
                        QQC2.Label { visible: modelData.optional; text: i18n("optional"); opacity: 0.7 }
                        QQC2.Label { text: Qt.locale().formattedDataSize(modelData.size); opacity: 0.7 }
                        SourceBadge { source: modelData.source; text: modelData.sourceName }
                    }
                }
            }
        }
    }
}

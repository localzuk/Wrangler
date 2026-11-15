// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ScrollView {
    id: tab

    required property QtObject inventory
    required property string refKey

    signal openItem(string refKey)

    readonly property var d: inventory.details(refKey)
    readonly property var chains: inventory.whyChains(refKey)
    readonly property var needs: inventory.dependenciesOf(refKey).filter(l => !l.optional)
    readonly property var neededBy: inventory.dependentsOf(refKey)

    padding: Kirigami.Units.largeSpacing
    contentWidth: availableWidth

    ColumnLayout {
        width: tab.availableWidth
        spacing: Kirigami.Units.largeSpacing

        Kirigami.Heading {
            level: 2
            text: tab.d.explicit ? i18n("You installed this") : (tab.d.orphan ? i18n("Nothing needs this") : i18n("Why is this installed?"))
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: tab.d.orphan === true
            type: Kirigami.MessageType.Warning
            text: tab.d.optionalOnly
                ? i18n("Nothing you chose depends on it. It stays only because something lists it as optional.")
                : i18n("It was installed as a dependency, but nothing that needs it is installed any more.")
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: tab.d.explicit === true
            wrapMode: Text.Wrap
            text: i18n("This is one of the things you chose to install, so it is a starting point rather than a dependency.")
        }

        Repeater {
            model: tab.d.explicit ? [] : tab.chains
            delegate: Flow {
                id: chainRow
                required property var modelData
                required property int index
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    visible: chainRow.index === 0
                    text: i18n("Shortest ways it got here:")
                    width: parent.width
                }
                Repeater {
                    model: chainRow.modelData
                    delegate: Row {
                        id: step
                        required property var modelData
                        required property int index
                        spacing: Kirigami.Units.smallSpacing
                        QQC2.Label {
                            visible: step.index > 0
                            text: "→"
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        QQC2.Button {
                            text: step.modelData.name + (step.index === 0 ? "  ★" : "")
                            flat: step.index > 0
                            onClicked: tab.openItem(step.modelData.key)
                        }
                    }
                }
            }
        }

        Kirigami.Heading { level: 2; text: i18n("Needed by (%1)", tab.neededBy.length); visible: tab.neededBy.length > 0 }
        Repeater {
            model: tab.neededBy
            delegate: QQC2.ItemDelegate {
                required property var modelData
                Layout.fillWidth: true
                onClicked: tab.openItem(modelData.key)
                contentItem: RowLayout {
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: modelData.name + (modelData.label ? "   via " + modelData.label : "")
                        elide: Text.ElideRight
                    }
                    QQC2.Label { visible: modelData.optional; text: i18n("optional"); opacity: 0.7 }
                    SourceBadge { source: modelData.source; text: modelData.sourceName }
                }
            }
        }

        Kirigami.Heading { level: 2; text: i18n("Needs (%1)", tab.needs.length); visible: tab.needs.length > 0 }
        Repeater {
            model: tab.needs
            delegate: QQC2.ItemDelegate {
                required property var modelData
                Layout.fillWidth: true
                onClicked: tab.openItem(modelData.key)
                contentItem: RowLayout {
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: modelData.name + (modelData.label ? "   (" + modelData.label + ")" : "")
                        elide: Text.ElideRight
                    }
                    QQC2.Label { text: Qt.locale().formattedDataSize(modelData.size); opacity: 0.7 }
                    SourceBadge { source: modelData.source; text: modelData.sourceName }
                }
            }
        }
    }
}

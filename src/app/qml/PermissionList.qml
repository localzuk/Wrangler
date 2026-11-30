// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// A Flatpak app's permissions in plain words (see FlatpakPermissions::describe), grouped, with broad ones marked.
ColumnLayout {
    id: list

    property var entries: [] // [{group, groupName, icon, title, detail, broad}]
    property bool compact: false // smaller, for the install window's cards

    spacing: list.compact ? 0 : Kirigami.Units.smallSpacing

    Repeater {
        model: list.entries
        delegate: ColumnLayout {
            id: entry
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: 0
            // A small heading where a new group starts.
            QQC2.Label {
                visible: !list.compact && (entry.index === 0 || list.entries[entry.index - 1].group !== entry.modelData.group)
                Layout.topMargin: entry.index === 0 ? 0 : Kirigami.Units.smallSpacing
                text: entry.modelData.groupName
                font.bold: true
                opacity: 0.8
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                Kirigami.Icon {
                    source: entry.modelData.icon
                    Layout.preferredWidth: list.compact ? Kirigami.Units.iconSizes.small : Kirigami.Units.iconSizes.smallMedium
                    Layout.preferredHeight: Layout.preferredWidth
                    Layout.alignment: Qt.AlignTop
                    color: entry.modelData.broad ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
                    isMask: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: entry.modelData.title
                        font: list.compact ? Kirigami.Theme.smallFont : Kirigami.Theme.defaultFont
                        color: entry.modelData.broad ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: text !== "" && !list.compact
                        wrapMode: Text.Wrap
                        text: entry.modelData.detail
                        opacity: 0.7
                        font: Kirigami.Theme.smallFont
                    }
                }
            }
        }
    }
}

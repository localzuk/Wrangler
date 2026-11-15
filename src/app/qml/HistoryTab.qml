// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ScrollView {
    id: tab

    required property QtObject inventory
    required property QtObject history
    required property string refKey

    readonly property var d: inventory.details(refKey)
    // pacman keys history by package name, Flatpak by application id, snaps by snap name.
    readonly property string historyName: d.source === 2 ? (d.id ?? "").split("/")[1] ?? "" : (d.id ?? "")
    property var entries: []
    function refresh() { entries = history.entriesFor(d.source ?? 0, historyName); }
    Component.onCompleted: { if (history.count === 0 && !history.loading) history.reload(); refresh(); }
    Connections { target: tab.history; function onLoaded() { tab.refresh(); } }
    onRefKeyChanged: refresh()

    padding: Kirigami.Units.largeSpacing
    contentWidth: availableWidth

    ColumnLayout {
        width: tab.availableWidth
        spacing: Kirigami.Units.smallSpacing
        Kirigami.Heading { level: 2; text: i18n("History of %1", tab.d.name ?? "") }
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.7
            visible: tab.entries.length === 0
            text: tab.history.loading ? i18n("Reading the logs…") : i18n("Nothing recorded for this item. AppImages and anything changed before the logs began are not listed.")
        }
        Repeater {
            model: tab.entries
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: Kirigami.Units.largeSpacing
                Kirigami.Icon {
                    source: modelData.action === "install" ? "list-add" : modelData.action === "remove" ? "list-remove" : modelData.action === "upgrade" ? "go-up" : modelData.action === "downgrade" ? "go-down" : "view-refresh"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                }
                QQC2.Label { text: modelData.time; Layout.preferredWidth: Kirigami.Units.gridUnit * 9; opacity: 0.7 }
                QQC2.Label { Layout.fillWidth: true; text: modelData.action + "  " + modelData.change + (modelData.detail ? "   (" + modelData.detail + ")" : ""); elide: Text.ElideRight }
            }
        }
    }
}

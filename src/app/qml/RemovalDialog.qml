// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import net.tonyayre.wrangler

// Review before anything is removed. Two uses:
//   items:   one or more items (refKeys); shows the options and, for a single item, the dependency graph
//   section: a ticked selection from the Cleanup page
Kirigami.Dialog {
    id: dialog

    required property QtObject inventory
    required property QtObject removal

    property string mode: "items"          // "items" | "section"
    property var targets: []               // refKeys, in "items" mode
    property string sectionId: ""          // in "section" mode
    property var selectedKeys: []
    property string heading: ""

    property bool withDeps: true
    property bool alsoConfig: false
    property var plan: ({})
    property bool showGraph: false

    function review() {
        plan = mode === "items"
            ? removal.preview(targets, withDeps, alsoConfig)
            : removal.previewSection(sectionId, selectedKeys);
    }
    function openFor(keys, title) {
        mode = "items"; targets = keys; heading = title;
        withDeps = true; alsoConfig = false; showGraph = keys.length === 1;
        review(); open();
    }
    function openSection(id, keys, title) {
        mode = "section"; sectionId = id; selectedKeys = keys; heading = title;
        withDeps = true; alsoConfig = false; showGraph = false;
        review(); open();
    }
    onWithDepsChanged: if (opened) review()
    onAlsoConfigChanged: if (opened) review()

    // Sized and centred against the whole window, not the page it is declared in: on a page below the toolbar a long
    // list ran past the bottom of the screen and hid the buttons. Taller content scrolls inside the dialog instead.
    parent: QQC2.Overlay.overlay
    title: heading
    padding: Kirigami.Units.largeSpacing
    preferredWidth: Kirigami.Units.gridUnit * 40
    maximumWidth: Kirigami.Units.gridUnit * 44 // wrapping text would otherwise stretch it to the window's width
    standardButtons: Kirigami.Dialog.NoButton

    customFooterActions: [
        Kirigami.Action {
            text: dialog.removal.dryRun ? i18n("Dry run") : i18n("Remove")
            icon.name: "edit-delete"
            enabled: dialog.plan.ok === true && !(dialog.plan.needsHelper === true)
            onTriggered: {
                const n = dialog.mode === "items"
                    ? dialog.removal.remove(dialog.targets, dialog.withDeps, dialog.alsoConfig)
                    : dialog.removal.cleanSection(dialog.sectionId, dialog.selectedKeys);
                dialog.close();
                applicationWindow().showJob(n);
            }
        },
        Kirigami.Action {
            text: i18n("Cancel")
            icon.name: "dialog-cancel"
            onTriggered: dialog.close()
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.removal.dryRun
            type: Kirigami.MessageType.Information
            text: i18n("Dry-run mode: confirming only records what would be done. Nothing on this system is changed.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.plan.needsHelper === true
            type: Kirigami.MessageType.Warning
            text: i18n("The Wrangler helper is not installed on this system, so package changes cannot be made from here.")
        }
        Repeater {
            model: dialog.plan.warnings ?? []
            delegate: Kirigami.InlineMessage {
                required property string modelData
                Layout.fillWidth: true
                visible: modelData.length > 0 && !(dialog.plan.needsHelper === true && modelData.indexOf("helper") >= 0)
                type: Kirigami.MessageType.Warning
                text: modelData
            }
        }

        // What to do about dependencies and settings.
        ColumnLayout {
            visible: dialog.mode === "items"
            spacing: 0
            QQC2.RadioButton {
                text: i18n("Remove only the selected item")
                checked: !dialog.withDeps
                onClicked: dialog.withDeps = false
            }
            QQC2.RadioButton {
                text: i18n("Remove it and the dependencies only it needed")
                checked: dialog.withDeps
                onClicked: dialog.withDeps = true
            }
            QQC2.CheckBox {
                text: i18n("Also delete its modified configuration files (pacman -n)")
                checked: dialog.alsoConfig
                onToggled: dialog.alsoConfig = checked
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.plan.blocked === true
            type: Kirigami.MessageType.Error
            text: {
                const b = dialog.plan.blockers ?? [];
                const parts = b.slice(0, 6).map(x => i18n("%1 needs %2", x.name, x.needs));
                return i18n("Cannot remove this: %1%2", parts.join("; "), b.length > 6 ? i18n(" and more") : "");
            }
        }

        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: dialog.plan.ok === true
            text: i18n("Removes %1 (%2) and frees %3.", i18np("%1 item", "%1 items", dialog.plan.count ?? 0), dialog.plan.bySource ?? "",
                       Qt.locale().formattedDataSize(dialog.plan.freedSize ?? 0))
            font.bold: true
        }
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: (dialog.plan.keptCount ?? 0) > 0
            opacity: 0.7
            text: i18np("Stays installed because something else needs it: %2",
                        "%1 items stay installed because something else needs them, including %2", dialog.plan.keptCount ?? 0, (dialog.plan.keptNames ?? []).slice(0, 8).join(", "))
        }

        // Single item: the graph, with what will be removed in red.
        DependencyGraphModel {
            id: graph
            inventory: dialog.inventory
            refKey: dialog.mode === "items" && dialog.targets.length === 1 ? dialog.targets[0] : ""
            direction: 0
            depth: 1 // direct dependencies: enough to see what goes with it and what stays
            highlightKeys: dialog.plan.graphKeys ?? []
        }
        QQC2.Button {
            visible: dialog.mode === "items" && dialog.targets.length === 1 && dialog.plan.ok === true
            text: dialog.showGraph ? i18n("Show list") : i18n("Show graph")
            icon.name: dialog.showGraph ? "view-list-tree" : "view-process-tree"
            onClicked: dialog.showGraph = !dialog.showGraph
        }
        GraphView {
            Layout.fillWidth: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 16
            visible: dialog.showGraph && dialog.mode === "items" && dialog.targets.length === 1 && !graph.useList
            graphModel: graph
        }
        QQC2.Label {
            visible: dialog.showGraph && dialog.mode === "items" && dialog.targets.length === 1 && !graph.useList
            opacity: 0.7
            font: Kirigami.Theme.smallFont
            text: i18n("Red: will be removed. Others stay installed.")
        }

        // The list (also the fallback when the graph is too big).
        ColumnLayout {
            visible: !(dialog.showGraph && dialog.mode === "items" && dialog.targets.length === 1 && !graph.useList)
            Layout.fillWidth: true
            spacing: 0
            Repeater {
                model: (dialog.plan.items ?? []).slice(0, 40)
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.largeSpacing
                    Rectangle { width: Kirigami.Units.smallSpacing; Layout.fillHeight: true; color: SourceColors.removed }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: modelData.name + (modelData.version ? "  " + modelData.version : "")
                        elide: Text.ElideRight
                        font.bold: modelData.target === true
                    }
                    QQC2.Label { text: modelData.sourceName; opacity: 0.7 }
                    QQC2.Label { text: Qt.locale().formattedDataSize(modelData.size); opacity: 0.7; Layout.minimumWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                }
            }
            QQC2.Label {
                visible: (dialog.plan.items ?? []).length > 40
                opacity: 0.7
                text: i18n("… and %1 more", (dialog.plan.items ?? []).length - 40)
            }
        }

        Kirigami.Heading { level: 4; text: i18n("Equivalent commands"); visible: (dialog.plan.commands ?? []).length > 0 }
        QQC2.Label {
            Layout.fillWidth: true
            visible: (dialog.plan.commands ?? []).length > 0
            wrapMode: Text.WrapAnywhere
            font.family: "monospace"
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            text: (dialog.plan.commands ?? []).slice(0, 8).join("\n") + ((dialog.plan.commands ?? []).length > 8 ? "\n…" : "")
        }
    }
}

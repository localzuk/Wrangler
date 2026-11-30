// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Switch on Flatpak, Snap, the AUR or AppImage support for this machine: each card says what is missing, "Set up"
// says exactly what will happen, and the task page then follows it.
Kirigami.Page {
    id: page

    required property QtObject setup
    required property QtObject jobs

    signal findInAur(string packageName)
    signal setupStarted(int jobId)

    title: i18n("Get more sources")
    padding: 0

    property var list: []
    property var plan: ({})
    property string planId: ""
    // Checking runs pacman-conf, flatpak and the package resolver, on a worker thread: the page shows a busy state.
    property bool checking: false
    property bool planning: false
    function refresh() { checking = true; setup.loadSources(); }
    Component.onCompleted: refresh()
    Connections {
        target: page.setup
        function onSourcesChanged() { page.refresh(); }
        function onSourcesLoaded(sources) { page.list = sources; page.checking = false; }
        function onPreviewLoaded(id, plan) {
            if (id !== page.planId) return;
            page.plan = plan;
            page.planning = false;
        }
    }
    Connections {
        target: page.jobs
        function onActiveCountChanged() { Qt.callLater(page.refresh); }
    }
    actions: Kirigami.Action {
        text: i18n("Check again")
        icon.name: "view-refresh"
        onTriggered: page.refresh()
    }

    function openPlan(id) {
        planId = id;
        plan = ({});
        planning = true;
        setup.loadPreview(id);
        confirm.open();
    }

    QQC2.ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            x: Kirigami.Units.largeSpacing
            y: Kirigami.Units.largeSpacing
            width: parent.width - Kirigami.Units.largeSpacing * 2
            spacing: Kirigami.Units.largeSpacing

            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.8
                text: i18n("Wrangler can find and manage apps from several places. Anything this machine is not ready for is listed here. “Set up” shows exactly what it will do before it does anything.")
            }

            // The first check, before there is anything to show.
            Kirigami.PlaceholderMessage {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.gridUnit * 2
                visible: page.checking && page.list.length === 0
                icon.name: "view-refresh"
                text: i18n("Checking what this machine is ready for…")
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    running: parent.visible
                    Accessible.name: i18n("Checking")
                }
            }

            Repeater {
                model: page.list
                delegate: ColumnLayout {
                    id: entry
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.largeSpacing
                    Kirigami.Heading {
                        visible: entry.index === 0 || page.list[entry.index - 1].group !== entry.modelData.group
                        level: 2
                        Layout.topMargin: entry.index === 0 ? 0 : Kirigami.Units.largeSpacing
                        text: entry.modelData.group === "launchers" ? i18n("Game launchers") : i18n("Software sources")
                    }
                Kirigami.AbstractCard {
                    id: card
                    property var modelData: entry.modelData
                    Layout.fillWidth: true
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        Kirigami.Icon {
                            source: card.modelData.state === "ready" ? "dialog-ok-apply" : card.modelData.icon
                            fallback: "package-x-generic"
                            Layout.preferredWidth: Kirigami.Units.iconSizes.large
                            Layout.preferredHeight: Kirigami.Units.iconSizes.large
                            Layout.alignment: Qt.AlignTop
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing
                            Kirigami.Heading { level: 3; text: card.modelData.name }
                            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; text: card.modelData.summary }
                            QQC2.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.bold: card.modelData.state === "ready"
                                color: card.modelData.state === "ready" ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.textColor
                                text: card.modelData.stateText
                            }
                        }
                        QQC2.Button {
                            Layout.alignment: Qt.AlignTop
                            visible: card.modelData.canEnable
                            highlighted: true
                            icon.name: "list-add"
                            text: i18n("Set up…")
                            onClicked: page.openPlan(card.modelData.id)
                        }
                        QQC2.Button {
                            Layout.alignment: Qt.AlignTop
                            visible: card.modelData.action.startsWith("aur:")
                            icon.name: "edit-find"
                            text: i18n("Find it in the AUR…")
                            onClicked: page.findInAur(card.modelData.action.substring(4))
                        }
                        QQC2.Button {
                            Layout.alignment: Qt.AlignTop
                            visible: card.modelData.action === "setupAur"
                            icon.name: "go-up"
                            text: i18n("Set up the AUR first…")
                            onClicked: page.openPlan("aur")
                        }
                        QQC2.Button {
                            Layout.alignment: Qt.AlignTop
                            visible: card.modelData.action.startsWith("setup:")
                            icon.name: "go-up"
                            text: i18n("Switch on multilib first…")
                            onClicked: page.openPlan(card.modelData.action.substring(6))
                        }
                    }
                }
                }
            }
        }
    }

    Kirigami.Dialog {
        id: confirm
        title: page.plan.title ?? i18n("Set up")
        preferredWidth: Kirigami.Units.gridUnit * 36
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                text: i18n("Set up now")
                icon.name: "dialog-ok-apply"
                enabled: !page.planning && page.plan.ok === true && page.plan.needsHelper !== true
                onTriggered: {
                    const id = page.setup.enable(page.planId);
                    confirm.close();
                    if (id > 0) page.setupStarted(id);
                }
            },
            Kirigami.Action {
                text: i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: confirm.close()
            }
        ]
        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            // Working out the plan asks the package manager, which can take a moment.
            RowLayout {
                visible: page.planning
                QQC2.BusyIndicator { running: page.planning; Accessible.name: i18n("Working out what this would do") }
                QQC2.Label { text: i18n("Working out what this would do…") }
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.plan.needsHelper === true
                type: Kirigami.MessageType.Warning
                text: i18n("The Wrangler helper is not installed on this system, so system changes cannot be made from here.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: (page.plan.error ?? "") !== ""
                type: Kirigami.MessageType.Error
                text: page.plan.error ?? ""
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: !page.planning
                text: i18np("This will do %1 thing, in order:", "This will do %1 things, in order:", (page.plan.steps ?? []).length)
            }
            Repeater {
                model: page.plan.steps ?? []
                delegate: ColumnLayout {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: 0
                    QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; font.bold: true; text: (index + 1) + ". " + modelData.title }
                    QQC2.Label { Layout.fillWidth: true; Layout.leftMargin: Kirigami.Units.gridUnit; wrapMode: Text.Wrap; opacity: 0.8; text: modelData.detail }
                    QQC2.Label { Layout.fillWidth: true; Layout.leftMargin: Kirigami.Units.gridUnit; wrapMode: Text.WrapAnywhere; opacity: 0.6; font.family: "monospace"; font.pointSize: Kirigami.Theme.smallFont.pointSize; text: modelData.commands.join("\n") }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: (page.plan.packages ?? []).length > 0
                wrapMode: Text.Wrap
                text: i18n("Packages: %1 (%2 to download)", (page.plan.packages ?? []).join(", "), Qt.locale().formattedDataSize(page.plan.downloadBytes ?? 0))
            }
            Repeater {
                model: page.plan.notes ?? []
                delegate: QQC2.Label { required property string modelData; Layout.fillWidth: true; wrapMode: Text.Wrap; color: Kirigami.Theme.neutralTextColor; text: "⚠ " + modelData }
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18n("You will be asked for your password where a step needs administrator rights. The next page shows the output as it happens.")
            }
        }
    }
}

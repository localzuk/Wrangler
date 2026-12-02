// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ScrollView {
    id: page

    required property QtObject inventory
    required property string refKey
    required property QtObject removal
    property bool autoRemove: false

    signal openItem(string refKey)

    property var d: inventory.details(refKey)
    property int uncategorised: inventory.uncategorisedCount()
    property var others: inventory.alsoInstalledAs(refKey)
    function refresh() {
        d = inventory.details(refKey);
        uncategorised = inventory.uncategorisedCount();
        others = inventory.alsoInstalledAs(refKey);
    }
    Connections {
        target: page.inventory
        function onOverridesChanged() { page.refresh(); }
        function onCountChanged() { page.refresh(); }
    }
    property var containerPlan: ({})
    property var unmanagedPlan: ({})
    property var fileList: []
    property bool filesLoaded: false

    padding: Kirigami.Units.largeSpacing
    contentWidth: availableWidth

    ColumnLayout {
        width: page.availableWidth
        spacing: Kirigami.Units.largeSpacing

        RowLayout {
            spacing: Kirigami.Units.largeSpacing
            AppIcon { iconSource: page.d.icon ?? ""; isApp: (page.d.kind ?? 0) <= 1; size: Kirigami.Units.iconSizes.large }
            Kirigami.Heading {
                text: page.d.name + "  " + page.d.version
                level: 1
            }
            SourceBadge {
                source: page.d.source ?? 0
                text: page.d.sourceName ?? ""
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: page.d.summary
            wrapMode: Text.Wrap
            visible: text.length > 0
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.d.source === 7
            type: Kirigami.MessageType.Warning
            text: i18n("Installed by hand, and not managed. No package manager knows this is here, so it will not be updated, and Wrangler cannot tell what it needs or what needs it. Removing it deletes it for good.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.d.duplicate === true
            type: Kirigami.MessageType.Warning
            text: page.d.duplicateNote
        }
        Flow {
            Layout.fillWidth: true
            visible: page.d.duplicate === true && (page.d.duplicateOthers ?? []).length > 0
            spacing: Kirigami.Units.smallSpacing
            Repeater {
                model: page.d.duplicateOthers ?? []
                delegate: QQC2.Button {
                    required property var modelData
                    icon.name: "go-next"
                    text: i18n("Open the %1 copy to remove it", modelData.sourceName)
                    onClicked: page.openItem(modelData.refKey)
                }
            }
        }

        // Screenshots, the long description and links from AppStream; for a Flatpak app, its permissions too.
        AppDetailsView {
            Layout.fillWidth: true
            visible: (page.d.appstreamId ?? "") !== "" || flatpakItemId !== "" || snapName !== ""
            service: applicationWindow().appDetails
            requestKey: page.refKey
            appstreamId: page.d.appstreamId ?? ""
            preferFlatpak: page.d.source === 2
            flatpakItemId: page.d.source === 2 && (page.d.kind ?? 99) === 0 ? (page.d.id ?? "") : ""
            snapName: page.d.source === 3 && (page.d.kind ?? 99) === 0 ? (page.d.id ?? "") : ""
        }

        // A game: native, or how well it runs through Proton according to ProtonDB's players.
        ColumnLayout {
            Layout.fillWidth: true
            visible: page.d.source === 5 && page.d.kind !== 2
            spacing: Kirigami.Units.smallSpacing
            Kirigami.Heading { level: 2; text: i18n("Running on Linux") }
            RowLayout {
                spacing: Kirigami.Units.largeSpacing
                ProtonBadge {
                    id: proton
                    service: applicationWindow().protonDb
                    appid: page.d.steamAppId ?? ""
                    platform: page.d.gamePlatform ?? ""
                }
                QQC2.BusyIndicator {
                    visible: !proton.isNative && proton.appid !== "" && proton.service.enabled && proton.info.known !== true
                    running: visible
                    implicitWidth: Kirigami.Units.iconSizes.smallMedium
                    implicitHeight: implicitWidth
                    Accessible.name: i18n("Asking ProtonDB")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: proton.isNative ? i18n("It has a Linux version, so it runs without Proton.")
                        : proton.appid === "" ? i18n("No ProtonDB rating: this game could not be matched to a Steam game for certain.")
                        : !proton.service.enabled ? i18n("ProtonDB ratings are switched off in Settings.")
                        : proton.info.known !== true ? i18n("Asking ProtonDB…")
                        : proton.info.reported === true ? i18np("Rated %2 by players who ran it through Proton (%1 report).", "Rated %2 by players who ran it through Proton (%1 reports).", proton.info.total, proton.info.label)
                        : i18n("Nobody has reported on it on ProtonDB yet.")
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: !proton.isNative && proton.appid !== ""
                wrapMode: Text.Wrap
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: page.d.steamAppIdFrom === "umu" ? i18n("Steam app %1, from the umu database Heroic keeps.", proton.appid)
                    : page.d.steamAppIdFrom === "name" ? i18n("Steam app %1: the one game in your Steam library with this name.", proton.appid)
                    : i18n("Steam app %1.", proton.appid)
            }
        }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.Label { Kirigami.FormData.label: i18n("Kind:"); text: page.d.kindName }
            QQC2.Label {
                Kirigami.FormData.label: i18n("Category:")
                text: page.d.category + "  (" + page.d.categoryReason + ")"
            }
            QQC2.Label { Kirigami.FormData.label: i18n("Installed size:"); text: Qt.locale().formattedDataSize(page.d.installedSize) }
            QQC2.Label {
                Kirigami.FormData.label: i18n("Installed as:")
                text: page.d.explicit ? i18n("Chosen by you") : i18n("Pulled in as a dependency")
            }
            QQC2.Label { Kirigami.FormData.label: i18n("Origin:"); text: page.d.origin; visible: text.length > 0 }
            QQC2.Label { Kirigami.FormData.label: i18n("Groups:"); text: page.d.groups; visible: text.length > 0 }
            QQC2.Label { Kirigami.FormData.label: i18n("Sandbox:"); text: page.d.confinement; visible: text.length > 0 }
            QQC2.Label { Kirigami.FormData.label: i18n("AppStream ID:"); text: page.d.appstreamId; visible: text.length > 0 }
            QQC2.Label {
                Kirigami.FormData.label: i18n("Location:")
                text: page.d.path
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
            }
            QQC2.Label {
                Kirigami.FormData.label: i18n("SHA-256:")
                text: page.d.sha256
                visible: text.length > 0
                font.family: "monospace"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
            }
        }

        Kirigami.Heading { text: i18n("Footprint"); level: 2 }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.d.orphan === true
            type: Kirigami.MessageType.Warning
            text: page.d.optionalOnly
                ? i18n("Nothing you chose needs this. It is only kept as an optional dependency of something else.")
                : i18n("Nothing you chose needs this any more. It is an orphan and a candidate for cleanup.")
        }
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: i18n("Removing this frees %1 across %2.",
                       Qt.locale().formattedDataSize(page.d.exclusiveSize ?? 0),
                       i18np("%1 item", "%1 items", page.d.exclusiveCount ?? 1))
        }
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: (page.d.reachableCount ?? 0) > 0
            opacity: 0.7
            text: i18n("It needs %1 items in total; %2 of them (%3) are also needed by other things, so they would stay.",
                       page.d.reachableCount ?? 0, page.d.sharedCount ?? 0,
                       Qt.locale().formattedDataSize(page.d.sharedSize ?? 0))
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: page.others.length > 0
            QQC2.Label { text: i18n("Also installed as:") ; font.bold: true }
            Repeater {
                model: page.others
                delegate: QQC2.ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.name + "  " + modelData.version + "  (" + modelData.sourceName + ")"
                    onClicked: page.openItem(modelData.key)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            QQC2.Button {
                text: i18n("Remove…")
                icon.name: "edit-delete"
                visible: page.d.source !== 4 && page.d.source !== 5 && page.d.source !== 6 && page.d.source !== 7 // AppImages have their own page; games belong to a launcher; containers have their own button
                onClicked: removalDialog.openFor([page.refKey], page.d.name)
            }
            QQC2.Button {
                visible: page.d.source === 6
                text: i18n("Remove…")
                icon.name: "edit-delete"
                onClicked: {
                    // The engine is asked on a worker thread; the dialog says so until it answers.
                    page.containerPlan = ({ loading: true });
                    applicationWindow().containerModel.loadPreview(page.refKey);
                    containerDialog.open();
                }
            }
            QQC2.Button {
                visible: page.d.source === 7
                text: i18n("Delete…")
                icon.name: "edit-delete"
                onClicked: {
                    page.unmanagedPlan = applicationWindow().unmanagedModel.preview(page.refKey);
                    unmanagedDialog.open();
                }
            }
            QQC2.Button {
                visible: page.d.source === 7
                text: i18n("Show folder")
                icon.name: "document-open-folder"
                onClicked: applicationWindow().unmanagedModel.showFolder(page.d.path ?? "")
            }
            QQC2.Button {
                visible: page.d.source === 5
                text: i18n("Modify…")
                icon.name: "configure"
                onClicked: applicationWindow().gamesModel.modify(page.d.launcher, page.d.gameId, page.d.launcherVariant ?? "")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: page.d.launcher === "steam" && page.d.kind !== 2
                    ? i18n("Opens this game's page in Steam: Properties and Uninstall are under the gear.")
                    : i18n("Opens %1. Manage it there.", page.d.sourceName)
            }
            QQC2.Button {
                visible: page.d.source === 5
                text: i18n("Show folder")
                icon.name: "document-open-folder"
                enabled: (page.d.path ?? "") !== ""
                onClicked: applicationWindow().gamesModel.showFolder(page.d.path)
            }
            QQC2.Label {
                visible: page.d.source === 6
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                text: i18n("Held by %1. Removing it asks you first, says what stands in the way, and never forces anything.", page.d.sourceName)
            }
            QQC2.Label {
                visible: page.d.source === 5
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                text: i18n("Managed by %1. Wrangler shows it and its size but changes nothing: use Modify to uninstall or adjust it there.", page.d.sourceName)
            }
            QQC2.Label {
                visible: page.d.source === 4
                opacity: 0.7
                text: i18n("AppImages are removed from the AppImages page.")
            }
            QQC2.Button {
                // Permission overrides belong to Plasma's Flatpak KCM; Wrangler just opens it on this app.
                visible: page.inventory.flatpakAppId(page.refKey) !== ""
                text: i18n("Permissions…")
                icon.name: "preferences-security"
                enabled: page.inventory.flatpakKcmAvailable()
                onClicked: page.inventory.openFlatpakPermissions(page.refKey)
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: enabled ? i18n("Open this app's permissions in System Settings")
                                           : i18n("Install flatpak-kcm to change this app's permissions from System Settings")
            }
        }
        Connections {
            target: applicationWindow().containerModel
            function onPreviewLoaded(refKey, plan) { if (refKey === page.refKey) page.containerPlan = plan; }
        }
        Kirigami.PromptDialog {
            id: containerDialog
            title: page.containerPlan.title ?? i18n("Remove?")
            subtitle: page.containerPlan.ok === true ? page.containerPlan.body : (page.containerPlan.body ?? "")
            standardButtons: Kirigami.Dialog.NoButton
            customFooterActions: [
                Kirigami.Action {
                    text: page.containerPlan.danger === true ? i18n("Delete the data") : i18n("Remove")
                    icon.name: "edit-delete"
                    enabled: page.containerPlan.ok === true && page.containerPlan.blocked !== true
                    onTriggered: {
                        const id = applicationWindow().containerModel.remove(page.refKey);
                        containerDialog.close();
                        if (id > 0) applicationWindow().showJob(id);
                    }
                },
                Kirigami.Action {
                    text: i18n("Cancel")
                    icon.name: "dialog-cancel"
                    onTriggered: containerDialog.close()
                }
            ]
            ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                RowLayout {
                    visible: page.containerPlan.loading === true
                    QQC2.BusyIndicator { running: parent.visible; Accessible.name: i18n("Asking the container engine") }
                    QQC2.Label { text: i18n("Asking the container engine…") }
                }
                Repeater {
                    model: page.containerPlan.blockers ?? []
                    delegate: Kirigami.InlineMessage {
                        required property string modelData
                        Layout.fillWidth: true
                        visible: true
                        type: Kirigami.MessageType.Warning
                        text: modelData
                    }
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: page.containerPlan.danger === true && page.containerPlan.blocked !== true
                    type: Kirigami.MessageType.Error
                    text: i18n("Volumes hold data that lives nowhere else, such as a database. Make sure you do not need it.")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: (page.containerPlan.command ?? "") !== ""
                    wrapMode: Text.WrapAnywhere
                    opacity: 0.7
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    text: page.containerPlan.command ?? ""
                }
            }
        }
        Kirigami.PromptDialog {
            id: unmanagedDialog
            title: page.unmanagedPlan.title ?? i18n("Delete?")
            subtitle: page.unmanagedPlan.body ?? ""
            standardButtons: Kirigami.Dialog.NoButton
            customFooterActions: [
                Kirigami.Action {
                    text: i18n("Delete it")
                    icon.name: "edit-delete"
                    enabled: page.unmanagedPlan.ok === true
                    onTriggered: {
                        const id = applicationWindow().unmanagedModel.remove(page.refKey);
                        unmanagedDialog.close();
                        if (id > 0) applicationWindow().showJob(id);
                    }
                },
                Kirigami.Action {
                    text: i18n("Cancel")
                    icon.name: "dialog-cancel"
                    onTriggered: unmanagedDialog.close()
                }
            ]
            ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: (page.unmanagedPlan.uninstaller ?? "") !== ""
                    type: Kirigami.MessageType.Information
                    text: i18n("It came with its own uninstaller, %1. Running that first may also clean up things outside this folder.", page.unmanagedPlan.uninstaller ?? "")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: (page.unmanagedPlan.command ?? "") !== ""
                    wrapMode: Text.WrapAnywhere
                    opacity: 0.7
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    text: page.unmanagedPlan.command ?? ""
                }
            }
        }
        Component.onCompleted: if (page.autoRemove) Qt.callLater(() => removalDialog.openFor([page.refKey], page.d.name))
        RemovalDialog {
            id: removalDialog
            inventory: page.inventory
            removal: page.removal
        }

        Kirigami.Heading { text: i18n("Category"); level: 2 }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.d.category === "Uncategorised"
            type: Kirigami.MessageType.Information
            text: i18n("No rule matched this item. Pick what it is and Wrangler will remember your choice.")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            QQC2.ComboBox {
                id: kindBox
                Accessible.name: i18n("Kind of item")
                model: page.inventory.kindChoices()
                textRole: "name"
                valueRole: "key"
                Layout.preferredWidth: Kirigami.Units.gridUnit * 11
                // Pre-select the item's current kind by its display name.
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(page.d.kindKey))
            }
            QQC2.ComboBox {
                id: categoryBox
                Accessible.name: i18n("Category")
                editable: true
                model: page.inventory.categoryChoices()
                Layout.fillWidth: true
                Component.onCompleted: {
                    const i = find(page.d.category);
                    if (i >= 0) {
                        currentIndex = i;
                    } else {
                        editText = "";
                    }
                }
            }
            QQC2.Button {
                text: i18n("Apply")
                icon.name: "dialog-ok-apply"
                enabled: categoryBox.editText.trim().length > 0
                onClicked: page.inventory.setOverride(page.refKey, kindBox.currentValue, categoryBox.editText)
            }
            QQC2.Button {
                text: i18n("Reset")
                icon.name: "edit-undo"
                visible: page.d.categoryReason === "user override"
                onClicked: page.inventory.clearOverride(page.refKey)
            }
        }
        QQC2.Button {
            visible: page.uncategorised > 0
            text: i18np("Next uncategorised (%1 left)", "Next uncategorised (%1 left)", page.uncategorised)
            icon.name: "go-next"
            onClicked: {
                const next = page.inventory.nextUncategorised(page.refKey);
                if (next !== "") {
                    page.openItem(next);
                }
            }
        }

        Kirigami.Heading { text: i18n("Files"); level: 2 }
        QQC2.Button {
            visible: !page.filesLoaded
            text: i18n("Show files")
            icon.name: "document-open-folder"
            onClicked: {
                page.fileList = page.inventory.filesFor(page.refKey);
                page.filesLoaded = true;
            }
        }
        QQC2.Label {
            visible: page.filesLoaded
            text: i18np("%1 file", "%1 files", page.fileList.length)
            opacity: 0.7
        }
        Repeater {
            // Cap what the UI instantiates; the full list stays available via the backend.
            model: page.filesLoaded ? page.fileList.slice(0, 500) : []
            delegate: QQC2.Label {
                required property string modelData
                Layout.fillWidth: true
                text: modelData
                font.family: "monospace"
                elide: Text.ElideMiddle
            }
        }
        QQC2.Label {
            visible: page.filesLoaded && page.fileList.length > 500
            text: i18n("… and %1 more", page.fileList.length - 500)
            opacity: 0.7
        }
    }
}

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject appImages

    title: i18n("AppImages")
    padding: 0

    property bool keepOriginals: false
    property var removing: null   // plan being reviewed in the dialog
    property string pendingRemoval: "" // asked for a plan; open the dialog when it is this one
    property var libraryPlan: null // what changing the library folder would do, while the user decides
    property string libraryError: ""
    property string moveStatus: ""

    function localPath(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/\//, ""));
    }
    function importUrls(urls) {
        for (const u of urls) {
            appImages.importFile(page.localPath(u), !page.keepOriginals);
        }
    }

    actions: [
        Kirigami.Action {
            text: i18n("Import…")
            icon.name: "document-import"
            onTriggered: picker.open()
        },
        Kirigami.Action {
            text: i18n("Keep originals")
            icon.name: "edit-copy"
            checkable: true
            checked: page.keepOriginals
            onToggled: page.keepOriginals = checked
        },
        Kirigami.Action {
            text: i18n("Check health")
            icon.name: "tools-wizard"
            onTriggered: page.appImages.checkHealth()
        },
        Kirigami.Action {
            text: i18n("Rescan")
            icon.name: "view-refresh"
            onTriggered: page.appImages.refresh()
        }
    ]

    Component.onCompleted: { appImages.refresh(); appImages.checkHealth(); }

    FileDialog {
        id: picker
        title: i18n("Import AppImages")
        fileMode: FileDialog.OpenFiles
        nameFilters: [i18n("AppImages (*.AppImage *.appimage)"), i18n("All files (*)")]
        onAccepted: page.importUrls(selectedFiles)
    }

    FolderDialog {
        id: libraryPicker
        title: i18n("Choose where your AppImages live")
        currentFolder: "file://" + page.appImages.library
        onAccepted: {
            const plan = page.appImages.planLibraryChange(selectedFolder.toString());
            page.libraryError = plan.ok ? "" : plan.error;
            if (!plan.ok) return;
            page.libraryPlan = plan;
            // Nothing to move: just switch, no question needed.
            if (plan.count === 0) page.appImages.changeLibrary(plan.folder, false);
            else moveDialog.open();
        }
    }

    Connections {
        target: page.appImages
        function onLibraryMoveProgress(done, total, name) {
            page.moveStatus = done < total ? i18n("Moving %1 of %2: %3", done + 1, total, name) : "";
        }
        function onOperationFinished(op, ok, message, path) {
            if (op === "library") { page.moveStatus = ""; if (!ok) page.libraryError = message; }
        }
        function onRemovalPlanReady(path, plan) {
            if (path !== page.pendingRemoval) return; // an older request the user has moved on from
            page.pendingRemoval = "";
            page.removing = plan;
            removeDialog.open();
        }
    }

    // The new folder is chosen; what about the AppImages already in the old one?
    Kirigami.Dialog {
        id: moveDialog
        title: i18n("Move your existing AppImages?")
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.NoButton
        preferredWidth: Kirigami.Units.gridUnit * 34
        customFooterActions: [
            Kirigami.Action {
                text: i18n("Move them")
                icon.name: "transform-move"
                onTriggered: { page.appImages.changeLibrary(page.libraryPlan.folder, true); moveDialog.close(); }
            },
            Kirigami.Action {
                text: i18n("Leave them where they are")
                icon.name: "dialog-ok"
                onTriggered: { page.appImages.changeLibrary(page.libraryPlan.folder, false); moveDialog.close(); }
            },
            Kirigami.Action {
                text: i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: moveDialog.close()
            }
        ]
        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.libraryPlan ? i18np("Your new AppImage folder will be %2.\n\nThere is %1 AppImage (%3) in %4. Move it to the new folder?",
                                              "Your new AppImage folder will be %2.\n\nThere are %1 AppImages (%3) in %4. Move them to the new folder?",
                                              page.libraryPlan.count, page.libraryPlan.folder,
                                              Qt.locale().formattedDataSize(page.libraryPlan.bytes), page.appImages.library) : ""
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.8
                text: i18n("Menu entries, shortcuts, autostart and kept previous versions are updated to follow them. If you leave them, they keep working where they are, and show up here as AppImages outside your library so you can move them later.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.libraryPlan && !page.libraryPlan.sameVolume
                type: Kirigami.MessageType.Information
                text: i18n("The new folder is on a different drive, so each file is copied first and the original is only removed once the copy is complete. This can take a while.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.libraryPlan && page.libraryPlan.clashes.length > 0
                type: Kirigami.MessageType.Warning
                text: page.libraryPlan ? i18n("These names already exist in the new folder and will not be overwritten; the moved copies get a new name: %1", page.libraryPlan.clashes.join(", ")) : ""
            }
        }
    }

    DropArea {
        id: drop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: drop => { if (drop.hasUrls) page.importUrls(drop.urls); }
    }

    QQC2.ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            // The scroll view's own padding does not reach this content, so the margins are made here: the same space
            // on the left as on the right.
            x: Kirigami.Units.largeSpacing
            y: Kirigami.Units.largeSpacing
            width: parent.width - Kirigami.Units.largeSpacing * 2
            spacing: Kirigami.Units.largeSpacing

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.largeSpacing
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.7
                    text: i18n("Library: %1. Drop AppImage files anywhere on this page to import them. Importing moves the file into the library and makes it executable; nothing is ever run to read it.", page.appImages.library)
                }
                QQC2.Button {
                    text: i18n("Change folder…")
                    icon.name: "folder-open"
                    enabled: !page.appImages.busy
                    onClicked: libraryPicker.open()
                }
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.libraryError !== ""
                type: Kirigami.MessageType.Warning
                text: page.libraryError
                showCloseButton: true
                onVisibleChanged: if (!visible) page.libraryError = ""
            }
            RowLayout {
                Layout.fillWidth: true
                visible: page.moveStatus !== ""
                QQC2.BusyIndicator { running: parent.visible }
                QQC2.Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: page.moveStatus }
            }

            // --- health ---
            Kirigami.AbstractCard {
                Layout.fillWidth: true
                visible: page.appImages.issues.length > 0
                contentItem: ColumnLayout {
                    RowLayout {
                        Kirigami.Heading { level: 3; text: i18np("%1 problem found", "%1 problems found", page.appImages.issues.length); Layout.fillWidth: true }
                        QQC2.Button {
                            text: i18n("Fix all")
                            icon.name: "dialog-ok-apply"
                            onClicked: page.appImages.fixAllIssues()
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.text: i18n("Fixes what Wrangler created. Launchers made by other programs are only removed with their own Fix button.")
                        }
                    }
                    Repeater {
                        model: page.appImages.issues
                        delegate: RowLayout {
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            Kirigami.Icon { source: "dialog-warning"; Layout.preferredWidth: Kirigami.Units.iconSizes.small; Layout.preferredHeight: Kirigami.Units.iconSizes.small }
                            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: modelData.message + (modelData.managed ? "" : " " + i18n("(not created by Wrangler)")) }
                            QQC2.Button {
                                text: modelData.kind === 0 ? i18n("Remove launcher") : i18n("Make executable")
                                onClicked: page.appImages.fixIssue(modelData.path)
                            }
                        }
                    }
                }
            }

            // --- strays ---
            Kirigami.AbstractCard {
                Layout.fillWidth: true
                visible: page.appImages.suggestions.length > 0
                contentItem: ColumnLayout {
                    Kirigami.Heading { level: 3; text: i18np("%1 AppImage found outside your library", "%1 AppImages found outside your library", page.appImages.suggestions.length) }
                    Repeater {
                        model: page.appImages.suggestions
                        delegate: RowLayout {
                            id: stray
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.largeSpacing
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                QQC2.Label { Layout.fillWidth: true; text: stray.modelData.name; font.bold: true; elide: Text.ElideRight }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: stray.modelData.identicalInLibrary
                                        ? i18n("%1 — identical to %2", stray.modelData.path, stray.modelData.identicalInLibrary)
                                        : stray.modelData.path
                                    elide: Text.ElideMiddle
                                    opacity: 0.6
                                    font: Kirigami.Theme.smallFont
                                }
                            }
                            QQC2.Button {
                                visible: !stray.modelData.identicalInLibrary
                                text: i18n("Move to library")
                                icon.name: "document-import"
                                onClicked: page.appImages.importFile(stray.modelData.path, true)
                            }
                            QQC2.Button {
                                visible: !stray.modelData.identicalInLibrary
                                text: i18n("Import and add to menu")
                                icon.name: "list-add"
                                onClicked: page.appImages.importAndAddToMenu(stray.modelData.path)
                            }
                            QQC2.Button {
                                visible: !!stray.modelData.identicalInLibrary
                                text: i18n("Delete this copy")
                                icon.name: "edit-delete"
                                onClicked: page.appImages.discardDuplicate(stray.modelData.path)
                            }
                        }
                    }
                }
            }

            // --- library ---
            Kirigami.Heading { level: 2; text: i18np("In your library (%1)", "In your library (%1)", page.appImages.items.length) }
            Kirigami.PlaceholderMessage {
                Layout.fillWidth: true
                visible: page.appImages.items.length === 0
                icon.name: "application-x-executable"
                text: i18n("No AppImages in your library yet")
                explanation: i18n("Import one with the button above, or drop files on this page.")
            }
            Repeater {
                model: page.appImages.items
                delegate: AppImageCard {
                    required property var modelData
                    Layout.fillWidth: true
                    appImages: page.appImages
                    item: modelData
                    onRemoveRequested: path => {
                        page.pendingRemoval = path;
                        page.appImages.requestRemovalPlan(path); // opens the dialog when the plan is ready
                    }
                }
            }
        }
    }

    // Review before removing: what goes with the app, and which settings folders to keep or take along.
    Kirigami.Dialog {
        id: removeDialog
        title: i18n("Remove this AppImage?")
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.NoButton
        preferredWidth: Kirigami.Units.gridUnit * 34
        property var chosen: []
        onOpened: chosen = []

        customFooterActions: [
            Kirigami.Action {
                text: i18n("Remove")
                icon.name: "edit-delete"
                onTriggered: {
                    page.appImages.remove(page.removing.path, removeDialog.chosen);
                    removeDialog.close();
                }
            },
            Kirigami.Action {
                text: i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: removeDialog.close()
            }
        ]

        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.removing && page.removing.toTrash ? i18n("These go to the trash, so you can restore them:") : i18n("These are deleted:")
                font.bold: true
            }
            Repeater {
                model: page.removing ? page.removing.files : []
                delegate: QQC2.Label {
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    elide: Text.ElideMiddle
                    font.family: "monospace"
                }
            }
            Kirigami.Heading {
                level: 4
                visible: page.removing && page.removing.related.length > 0
                text: i18n("These folders look like this app's settings. They are kept unless you tick them:")
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Repeater {
                model: page.removing ? page.removing.related : []
                delegate: QQC2.CheckBox {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.path + "  (" + Qt.locale().formattedDataSize(modelData.size) + ")"
                    onToggled: {
                        const c = removeDialog.chosen.filter(p => p !== modelData.path);
                        if (checked) c.push(modelData.path);
                        removeDialog.chosen = c;
                    }
                }
            }
        }
    }
}

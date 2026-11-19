// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.AbstractCard {
    id: card

    required property QtObject appImages
    required property var item          // {path, name, version, size, duplicate, duplicateNote}
    signal removeRequested(string path)

    // Re-evaluated whenever the controller says some state changed.
    // Answered from a cache at once and refreshed in the background, so scrolling the list never waits on an AppImage.
    readonly property var st: { appImages.revision; return appImages.cachedState(item.path); }
    property bool expanded: false
    property var upd: null              // last update check
    property real got: 0
    property real total: 0
    property bool downloading: false

    Connections {
        target: card.appImages
        function onUpdateChecked(path, result) { if (path === card.item.path) card.upd = result; }
        function onUpdateProgress(path, received, tot) {
            if (path === card.item.path) { card.downloading = true; card.got = received; card.total = tot; }
        }
        function onOperationFinished(op, ok, message, path) { if (op === "update") card.downloading = false; }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.largeSpacing
            AppIcon { iconSource: card.item.icon ?? "" }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                QQC2.Label {
                    Layout.fillWidth: true
                    text: card.item.name + (card.item.version ? "  " + card.item.version : "")
                    font.bold: true
                    elide: Text.ElideRight
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: card.item.path
                    elide: Text.ElideMiddle
                    opacity: 0.6
                    font: Kirigami.Theme.smallFont
                }
            }
            Kirigami.Chip { visible: card.st.inMenu; text: i18n("Menu"); checkable: false; closable: false }
            Kirigami.Chip { visible: card.st.hasShortcut; text: i18n("Shortcut"); checkable: false; closable: false }
            Kirigami.Chip { visible: card.st.autostart; text: i18n("Autostart"); checkable: false; closable: false }
            Kirigami.Icon {
                visible: !card.st.executable
                source: "dialog-warning"
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                QQC2.ToolTip.text: i18n("Not executable, so it will not start")
                QQC2.ToolTip.visible: noexecHover.hovered
                HoverHandler { id: noexecHover }
            }
            QQC2.Label { text: Qt.locale().formattedDataSize(card.item.size); opacity: 0.7 }
            QQC2.ToolButton {
                icon.name: card.expanded ? "arrow-up" : "arrow-down"
                Accessible.name: card.expanded ? i18n("Hide the options") : i18n("Show the options")
                onClicked: card.expanded = !card.expanded
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: card.item.duplicate
            type: Kirigami.MessageType.Warning
            text: card.item.duplicateNote
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: card.expanded
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator { Layout.fillWidth: true }

            Kirigami.FormLayout {
                Layout.fillWidth: true
                // Until the real settings are known, nothing here may be changed or saved over them.
                enabled: !(card.st.loading ?? false)
                QQC2.Switch {
                    Kirigami.FormData.label: i18n("Application menu:")
                    text: i18n("Show in the menu")
                    checked: card.st.inMenu
                    onToggled: card.appImages.setInMenu(card.item.path, checked)
                }
                QQC2.Switch {
                    Kirigami.FormData.label: i18n("Desktop:")
                    text: i18n("Desktop shortcut")
                    checked: card.st.hasShortcut
                    onToggled: card.appImages.setShortcut(card.item.path, checked)
                }
                QQC2.Switch {
                    Kirigami.FormData.label: i18n("Login:")
                    text: i18n("Start when I log in")
                    checked: card.st.autostart
                    onToggled: card.appImages.setAutostart(card.item.path, checked)
                }
                QQC2.TextField {
                    id: args
                    Kirigami.FormData.label: i18n("Launch arguments:")
                    Layout.fillWidth: true
                    text: card.st.args
                    placeholderText: i18n("e.g. --no-sandbox")
                }
                QQC2.TextArea {
                    id: env
                    Kirigami.FormData.label: i18n("Environment:")
                    Layout.fillWidth: true
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 4
                    text: card.st.env
                    placeholderText: i18n("One KEY=VALUE per line")
                }
                QQC2.CheckBox {
                    id: firejail
                    text: i18n("Run in Firejail (if installed)")
                    checked: card.st.firejail
                }
                RowLayout {
                    QQC2.Button {
                        text: i18n("Save launch options")
                        icon.name: "document-save"
                        onClicked: card.appImages.saveSettings(card.item.path, args.text, env.text, firejail.checked)
                    }
                    QQC2.Button {
                        text: i18n("Run")
                        icon.name: "media-playback-start"
                        onClicked: card.appImages.runOnce(card.item.path)
                    }
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: (card.st.updateWaiting ?? "") !== ""
                type: Kirigami.MessageType.Information
                text: i18n("CurseForge has already downloaded version %1 and is waiting to apply it the next time it starts. Check for updates to put it in place now.", card.st.updateWaiting)
            }

            // Updates: nothing is contacted until the button is pressed.
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.largeSpacing
                QQC2.Button {
                    text: i18n("Check for updates")
                    icon.name: "view-refresh"
                    enabled: card.st.hasUpdateInfo && !card.downloading
                    onClicked: { card.upd = null; card.appImages.checkUpdate(card.item.path); }
                    QQC2.ToolTip.text: i18n("This AppImage does not say where its updates come from.")
                    QQC2.ToolTip.visible: !card.st.hasUpdateInfo && hovered
                }
                QQC2.Button {
                    visible: card.upd !== null && card.upd.ok && card.upd.available
                    enabled: !card.downloading
                    text: i18n("Update to %1", card.upd ? (card.upd.label ?? card.upd.latestName) : "")
                    icon.name: "download"
                    onClicked: card.appImages.update(card.item.path)
                }
                QQC2.Button {
                    visible: card.st.hasPrevious
                    text: i18n("Roll back")
                    icon.name: "edit-undo"
                    enabled: !card.downloading
                    onClicked: card.appImages.rollback(card.item.path)
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.8
                    text: {
                        if (card.downloading) return i18n("Downloading… %1 of %2", Qt.locale().formattedDataSize(card.got), Qt.locale().formattedDataSize(card.total));
                        if (card.upd === null) return "";
                        if (!card.upd.ok) return card.upd.error;
                        return card.upd.available ? i18n("%1 is available. %2.", card.upd.label ?? card.upd.latestName, card.upd.note) : i18n("Up to date. %1.", card.upd.note);
                    }
                }
            }
            QQC2.ProgressBar {
                Layout.fillWidth: true
                visible: card.downloading
                from: 0
                to: Math.max(1, card.total)
                value: card.got
            }

            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                QQC2.Button {
                    text: i18n("Remove…")
                    icon.name: "edit-delete"
                    onClicked: card.removeRequested(card.item.path)
                }
            }
        }
    }
}

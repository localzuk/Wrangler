// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Review before switching the apps marked Replace on Cleanup's Preferred sources tab. Every install is planned by its
// package manager first; each new copy goes in before its old one is removed, in one task.
Kirigami.Dialog {
    id: dialog

    required property QtObject sourceReview
    readonly property var plan: sourceReview?.plan ?? ({})
    property bool acceptClassic: false

    function openReview() {
        acceptClassic = false;
        sourceReview.review();
        open();
    }

    // Sized and centred against the whole window, not the page it is declared in: on a page below the toolbar a long
    // list ran past the bottom of the screen and hid the buttons. Taller content scrolls inside the dialog instead.
    parent: QQC2.Overlay.overlay
    title: i18n("Switch to your preferred sources")
    padding: Kirigami.Units.largeSpacing
    preferredWidth: Kirigami.Units.gridUnit * 40
    maximumWidth: Kirigami.Units.gridUnit * 44
    standardButtons: Kirigami.Dialog.NoButton

    customFooterActions: [
        Kirigami.Action {
            readonly property int count: (dialog.plan.okCount ?? 0) - ((dialog.plan.classicCount ?? 0) > 0 && !dialog.acceptClassic ? dialog.plan.classicCount : 0)
            text: dialog.sourceReview?.dryRun ? i18n("Dry run") : i18np("Switch %1 app", "Switch %1 apps", count)
            icon.name: "exchange-positions"
            enabled: !(dialog.sourceReview?.planning ?? true) && dialog.plan.ok === true && !(dialog.plan.needsHelper === true) && count > 0
            onTriggered: {
                const id = dialog.sourceReview.replace(dialog.acceptClassic);
                dialog.close();
                applicationWindow().showJob(id);
            }
        },
        Kirigami.Action {
            text: i18n("Cancel")
            icon.name: "dialog-cancel"
            onTriggered: dialog.close()
        }
    ]

    // Wrapping labels report their whole text as one line for their natural width, which made the dialog as wide as
    // the window and its text run under the scroll bar. A fixed width here lets the text wrap to what is really there.
    Item {
        implicitWidth: Kirigami.Units.gridUnit * 38
        implicitHeight: content.implicitHeight

        ColumnLayout {
            id: content
            width: parent.width
            spacing: Kirigami.Units.smallSpacing

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: dialog.sourceReview?.dryRun ?? false
                type: Kirigami.MessageType.Information
                text: i18n("Dry-run mode: confirming only records what would be done. Nothing on this system is changed.")
            }
            RowLayout {
                visible: dialog.sourceReview?.planning ?? false
                QQC2.BusyIndicator { running: parent.visible }
                QQC2.Label { text: i18n("Working out what each install would do…") }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: !(dialog.sourceReview?.planning ?? false) && dialog.plan.rows !== undefined
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: i18n("Each new copy is installed first. The old one is removed only after its replacement is in, so an install that fails leaves that app as it was. Settings and data stored by the old copy are not moved: Flatpak and Snap apps keep theirs in their own folders.")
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
                        visible: modelData.length > 0
                        type: Kirigami.MessageType.Warning
                        text: modelData
                    }
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: dialog.plan.filesChecked === false
                    type: Kirigami.MessageType.Information
                    text: i18n("pacman's file lists are not downloaded (pacman -Fy), so files in the way of the new packages can only be found during the switch. An app that meets one is left as it is, and the others go ahead.")
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: (dialog.plan.failedCount ?? 0) > 0
                    type: Kirigami.MessageType.Warning
                    text: i18np("%1 app cannot be switched right now (see below) and is left as it is.", "%1 apps cannot be switched right now (see below) and are left as they are.", dialog.plan.failedCount ?? 0)
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.7
                    visible: (dialog.plan.okCount ?? 0) > 0
                    text: (dialog.plan.nativeCount ?? 0) > 0
                        ? i18n("About %1 to download. The %2 from the package repositories are installed together, in one pacman transaction.", Qt.locale().formattedDataSize(dialog.plan.downloadBytes ?? 0), i18np("%1 app", "%1 apps", dialog.plan.nativeCount))
                        : i18n("About %1 to download.", Qt.locale().formattedDataSize(dialog.plan.downloadBytes ?? 0))
                }

                Repeater {
                    model: dialog.plan.rows ?? []
                    delegate: RowLayout {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        Kirigami.Icon {
                            source: !row.modelData.ok ? "dialog-error"
                                : (row.modelData.classic && !dialog.acceptClassic ? "dialog-warning" : "dialog-ok")
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                            Layout.alignment: Qt.AlignTop
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            QQC2.Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: i18nc("app name: old source and version → new source and version", "%1: %2 %3 → %4 %5", row.modelData.name,
                                            row.modelData.fromName, row.modelData.fromVersion || i18nc("version", "(unknown)"),
                                            row.modelData.toName, row.modelData.version || i18nc("version", "(unknown)"))
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                wrapMode: Text.Wrap
                                opacity: 0.7
                                font: Kirigami.Theme.smallFont
                                text: !row.modelData.ok ? (row.modelData.error || i18n("It cannot be installed from here."))
                                    : row.modelData.leftover ? i18n("Already installed: only the old copy is removed.")
                                    : (row.modelData.classic && !dialog.acceptClassic ? i18n("Classic snap: left as it is unless you allow it below.") : "")
                            }
                            // Files no package owns that the new package would write over: listed, and moved aside
                            // (never overwritten) only if the user ticks the box for this app.
                            Repeater {
                                model: row.modelData.files ?? []
                                delegate: QQC2.Label {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    font: Kirigami.Theme.smallFont
                                    text: i18nc("a file in the way: path, size, date", "• %1  (%2, %3)", modelData.path,
                                                Qt.locale().formattedDataSize(modelData.size),
                                                Qt.formatDate(modelData.modified, Qt.locale().dateFormat(Locale.ShortFormat)))
                                }
                            }
                            QQC2.CheckBox {
                                visible: row.modelData.canSetAside === true
                                checked: row.modelData.setAside === true
                                enabled: !(dialog.sourceReview?.planning ?? true)
                                text: i18np("Set this file aside and switch", "Set these %1 files aside and switch", (row.modelData.files ?? []).length)
                                onToggled: dialog.sourceReview.setSetAside(row.modelData.key, checked)
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                QQC2.ToolTip.text: i18n("No package owns these files; someone put them there by hand, or another copy of the app told you to. They are moved to /var/lib/wrangler/set-aside (not deleted), and moved back if the install fails.")
                            }
                        }
                    }
                }

                QQC2.CheckBox {
                    visible: (dialog.plan.classicCount ?? 0) > 0
                    checked: dialog.acceptClassic
                    onToggled: dialog.acceptClassic = checked
                    text: i18np("Also install the classic snap, which is not sandboxed and runs with the same access as you", "Also install the %1 classic snaps, which are not sandboxed and run with the same access as you", dialog.plan.classicCount ?? 0)
                }

                Kirigami.Heading { level: 4; text: i18n("Equivalent commands"); visible: (dialog.plan.commands ?? []).length > 0 }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: (dialog.plan.commands ?? []).length > 0
                    wrapMode: Text.WrapAnywhere
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    text: (dialog.plan.commands ?? []).slice(0, 12).join("\n") + ((dialog.plan.commands ?? []).length > 12 ? "\n…" : "")
                }
            }
        }
    }
}

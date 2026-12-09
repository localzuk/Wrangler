// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject updates
    required property QtObject jobs

    signal openAppImages()
    signal reviewAur(string name)
    readonly property var aurSection: s.aur ?? ({})
    readonly property var steamSection: s.steam ?? ({})

    title: i18n("Updates")
    padding: 0

    readonly property var s: updates.summary
    readonly property var nat: s.native ?? ({})
    readonly property var fp: s.flatpak ?? ({})
    readonly property var sn: s.snap ?? ({})
    property var ticked: ({})   // key -> bool, for Flatpak and snap rows
    property bool takeOver: true // remove the installed packages a new one takes over from (nat.takeovers)

    function isTicked(item) { return ticked[item.key] === undefined ? item.selected === true : ticked[item.key]; }
    function setTicked(key, on) { const t = Object.assign({}, ticked); t[key] = on; ticked = t; }
    function selected(list) { return (list ?? []).filter(i => isTicked(i)).map(i => i.key); }
    readonly property var fpKeys: { ticked; return selected(fp.items); }
    readonly property var snKeys: { ticked; return selected(sn.items); }
    readonly property bool nativeCount: (nat.count ?? 0) > 0
    readonly property bool anything: nativeCount || fpKeys.length > 0 || snKeys.length > 0

    actions: [
        Kirigami.Action {
            text: i18n("Check now")
            icon.name: "view-refresh"
            enabled: !page.updates.checking
            onTriggered: page.updates.check()
        },
        Kirigami.Action {
            text: i18n("Refresh package lists")
            icon.name: "download"
            onTriggered: page.updates.refreshDatabases()
        },
        Kirigami.Action {
            text: i18n("Check the news")
            icon.name: "news-subscribe"
            enabled: !page.updates.newsChecking
            onTriggered: page.updates.checkNews()
        }
    ]

    // Every visit checks again, and so does coming back to the window after a while: the list must match what the
    // mirrors have now, or the update is refused part way. The update button stays off until the check is done.
    property double lastCheckMs: 0
    readonly property int staleAfterMs: 5 * 60 * 1000
    Component.onCompleted: {
        if (!updates.checking) updates.check();
        updates.checkNews();
    }
    Connections {
        target: page.updates
        function onChecked() { page.lastCheckMs = Date.now(); }
        // A list that is being replaced cannot be confirmed.
        function onCheckingChanged() { if (page.updates.checking) confirm.close(); }
    }
    Connections {
        target: applicationWindow()
        function onActiveChanged() {
            if (applicationWindow().active && !page.updates.checking && Date.now() - page.lastCheckMs > page.staleAfterMs)
                page.updates.check();
        }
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

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.updates.dryRun
                type: Kirigami.MessageType.Information
                text: i18n("Dry-run mode: updating only records what would be done. Nothing on this system is changed.")
            }

            // ---- the one-line summary and the button
            Kirigami.AbstractCard {
                Layout.fillWidth: true
                contentItem: GridLayout {
                    // Side by side when there is room; on a narrow window the button goes under the text.
                    columns: page.width > Kirigami.Units.gridUnit * 36 ? 3 : 1
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.smallSpacing
                    ColumnLayout {
                        Layout.fillWidth: true
                        Kirigami.Heading {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            level: 2
                            text: page.updates.checking ? i18n("Checking…")
                                : (page.s.total && page.s.total.count > 0 ? i18np("%1 update available", "%1 updates available", page.s.total.count) : i18n("Everything is up to date"))
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            opacity: 0.7
                            visible: page.s.total !== undefined && page.s.total.count > 0
                            text: i18n("%1 to download", Qt.locale().formattedDataSize(page.s.total ? page.s.total.downloadBytes : 0))
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            opacity: 0.7
                            font: Kirigami.Theme.smallFont
                            visible: page.s.checkedAt !== undefined
                            text: i18n("Checked %1 against the newest package lists. Installing updates refreshes the system's own lists first.", page.s.checkedAt ?? "")
                        }
                    }
                    QQC2.BusyIndicator { visible: page.updates.checking; running: visible }
                    QQC2.Button {
                        Layout.fillWidth: true
                        Layout.maximumWidth: implicitWidth
                        text: page.updates.dryRun ? i18n("Dry run: update everything selected") : i18n("Update everything selected")
                        icon.name: "wrangler-updates"
                        highlighted: true
                        enabled: page.anything && !page.updates.checking && !(page.nativeCount && !page.updates.helperInstalled && !page.updates.dryRun)
                        onClicked: confirm.open()
                    }
                }
            }

            // ---- news first: this is what stops an update from breaking the system
            Repeater {
                model: page.updates.news.filter(n => n.recent)
                delegate: Kirigami.InlineMessage {
                    required property var modelData
                    Layout.fillWidth: true
                    visible: true
                    type: modelData.manual ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
                    text: "<b>" + modelData.source + ": " + modelData.title + "</b> (" + modelData.date + ")"
                          + (modelData.manual ? "<br>" + i18n("This post says an update needs something done by hand. Read it before updating.") : "")
                          + (modelData.summary ? "<br>" + modelData.summary : "")
                    actions: Kirigami.Action {
                        text: i18n("Read the post")
                        icon.name: "internet-services"
                        onTriggered: Qt.openUrlExternally(modelData.link)
                    }
                }
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.updates.newsErrors.length > 0
                type: Kirigami.MessageType.Information
                text: i18n("Some news feeds could not be read: %1", page.updates.newsErrors.join("; "))
            }

            // ---- pacman: always the whole system
            Kirigami.AbstractCard {
                Layout.fillWidth: true
                visible: page.nat.enabled === true
                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        SourceBadge { source: 0; text: i18n("System (pacman)") }
                        Item { Layout.fillWidth: true }
                        QQC2.Label {
                            visible: page.nat.ok === true
                            text: i18np("%1 package", "%1 packages", page.nat.count ?? 0) + " · " + Qt.locale().formattedDataSize(page.nat.downloadBytes ?? 0)
                            opacity: 0.7
                        }
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        text: i18n("pacman updates the whole system together. Updating only some packages can leave it broken, so this is all or nothing.")
                    }
                    QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; visible: page.nat.ok === false; color: Kirigami.Theme.negativeTextColor; text: page.nat.error ?? "" }
                    Kirigami.InlineMessage {
                        Layout.fillWidth: true
                        visible: (page.nat.heldBack ?? []).length > 0
                        type: Kirigami.MessageType.Warning
                        text: i18n("Held back by IgnorePkg in pacman.conf: %1. Updating everything else while these stay old can break things.", (page.nat.heldBack ?? []).join(", "))
                    }
                    // A new package takes over from installed ones that pacman would leave in place, so the update
                    // would stop on their files. Removing them goes in the same transaction, only if ticked.
                    Kirigami.InlineMessage {
                        Layout.fillWidth: true
                        visible: (page.nat.takeovers ?? []).length > 0
                        type: page.takeOver ? Kirigami.MessageType.Information : Kirigami.MessageType.Warning
                        text: (page.nat.takeovers ?? []).map(t => i18nc("new package takes over from old ones", "%1 takes over from %2, which is still installed.", t.by, t.packages.join(", "))).join(" ")
                              + " " + (page.takeOver
                                       ? i18n("pacman will not remove the old packages by itself, so they are removed as part of this update. Anything that needs them is then served by the new package.")
                                       : i18n("Left installed, the old packages will most likely stop the update on files they share with the new one."))
                    }
                    QQC2.CheckBox {
                        visible: (page.nat.takeovers ?? []).length > 0
                        checked: page.takeOver
                        text: i18n("Remove the packages that are taken over as part of the update")
                        onToggled: page.takeOver = checked
                    }
                    Kirigami.InlineMessage {
                        Layout.fillWidth: true
                        visible: page.nat.rebootAdvised === true
                        type: Kirigami.MessageType.Information
                        text: i18n("This includes the kernel or core system libraries. Restart when convenient afterwards.")
                    }
                    Repeater {
                        model: page.nat.warnings ?? []
                        delegate: QQC2.Label { required property string modelData; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "⚠ " + modelData; color: Kirigami.Theme.neutralTextColor }
                    }
                    Kirigami.InlineMessage {
                        Layout.fillWidth: true
                        visible: page.nativeCount && !page.updates.helperInstalled && !page.updates.dryRun
                        type: Kirigami.MessageType.Warning
                        text: i18n("The Wrangler helper is not installed, so pacman updates cannot be made from here.")
                    }
                    Repeater {
                        model: (page.nat.items ?? []).slice(0, 80)
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            QQC2.Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; font.bold: true }
                            QQC2.Label { Layout.fillWidth: true; Layout.preferredWidth: Math.ceil(implicitWidth) + 1; Layout.maximumWidth: Math.ceil(implicitWidth) + 1; elide: Text.ElideMiddle; text: modelData.old ? modelData.old + " → " + modelData.new : i18n("new: %1", modelData.new); opacity: 0.7 }
                            QQC2.Label { text: Qt.locale().formattedDataSize(modelData.download); opacity: 0.7; Layout.minimumWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                        }
                    }
                    QQC2.Label { visible: (page.nat.items ?? []).length > 80; opacity: 0.7; text: i18n("… and %1 more", (page.nat.items ?? []).length - 80) }
                }
            }

            // ---- Flatpak and snaps: per item
            Repeater {
                model: [{ id: "flatpak", title: i18n("Flatpak"), src: 2 }, { id: "snap", title: i18n("Snap"), src: 3 }]
                delegate: Kirigami.AbstractCard {
                    id: card
                    required property var modelData
                    readonly property var section: modelData.id === "flatpak" ? page.fp : page.sn
                    Layout.fillWidth: true
                    visible: card.section.enabled === true && (card.section.items ?? []).length > 0
                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.smallSpacing
                        RowLayout {
                            SourceBadge { source: card.modelData.src; text: card.modelData.title }
                            Item { Layout.fillWidth: true }
                            QQC2.Label { text: Qt.locale().formattedDataSize(card.section.downloadBytes ?? 0); opacity: 0.7 }
                        }
                        Repeater {
                            model: card.section.items ?? []
                            delegate: QQC2.CheckDelegate {
                                required property var modelData
                                Layout.fillWidth: true
                                checked: { page.ticked; return page.isTicked(modelData); }
                                onToggled: page.setTicked(modelData.key, checked)
                                contentItem: RowLayout {
                                    Layout.leftMargin: Kirigami.Units.gridUnit * 2
                                    QQC2.Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; font.bold: true }
                                    QQC2.Label { Layout.fillWidth: true; Layout.preferredWidth: Math.ceil(implicitWidth) + 1; Layout.maximumWidth: Math.ceil(implicitWidth) + 1; elide: Text.ElideMiddle; text: modelData.old ? modelData.old + " → " + modelData.new : (modelData.detail ?? ""); opacity: 0.7 }
                                    QQC2.Label { text: Qt.locale().formattedDataSize(modelData.download); opacity: 0.7 }
                                }
                            }
                        }
                    }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: page.fp.ok === false
                color: Kirigami.Theme.neutralTextColor
                wrapMode: Text.Wrap
                text: page.fp.error ?? ""
            }

            Kirigami.AbstractCard {
                Layout.fillWidth: true
                visible: page.aurSection.enabled === true && (page.aurSection.items ?? []).length > 0
                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        SourceBadge { source: 1; text: i18n("AUR") }
                        QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.8; text: i18n("Each AUR update needs its recipe read again, so these are never part of “update everything”.") }
                    }
                    Repeater {
                        model: page.aurSection.items ?? []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            QQC2.Label { Layout.fillWidth: true; text: modelData.name; font.bold: true; elide: Text.ElideRight }
                            QQC2.Label { Layout.fillWidth: true; Layout.preferredWidth: Math.ceil(implicitWidth) + 1; Layout.maximumWidth: Math.ceil(implicitWidth) + 1; elide: Text.ElideMiddle; text: modelData.old + " → " + modelData.new; opacity: 0.7 }
                            QQC2.Label { visible: modelData.flagged; text: i18n("flagged out of date"); color: Kirigami.Theme.neutralTextColor; font: Kirigami.Theme.smallFont }
                            QQC2.Button { text: i18n("Review and update…"); icon.name: "wrangler-review"; onClicked: page.reviewAur(modelData.name) }
                        }
                    }
                }
            }

            // ---- Steam: what Steam itself has recorded as waiting. Steam does the updating.
            Kirigami.AbstractCard {
                Layout.fillWidth: true
                visible: page.steamSection.enabled === true && (page.steamSection.items ?? []).length > 0
                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        SourceBadge { source: -1; text: i18n("Steam") }
                        QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.8; text: i18n("Steam updates its own games, usually when it is running. This is what Steam recorded as waiting the last time it checked, so it can be out of date if Steam has not been open lately. Wrangler cannot start these updates.") }
                        QQC2.Button {
                            text: i18n("Open Steam's downloads")
                            icon.name: "folder-download"
                            onClicked: applicationWindow().gamesModel.modify("steam", "downloads", "")
                        }
                    }
                    Repeater {
                        model: page.steamSection.items ?? []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            QQC2.Label { Layout.fillWidth: true; text: modelData.name; font.bold: true; elide: Text.ElideRight }
                            QQC2.Label { visible: modelData.runtime; text: i18n("runtime"); opacity: 0.6; font: Kirigami.Theme.smallFont }
                            QQC2.Label { text: modelData.bytes > 0 ? i18n("%1 to download", Qt.locale().formattedDataSize(modelData.bytes)) : i18n("size not recorded"); opacity: 0.7 }
                        }
                    }
                }
            }

            Kirigami.AbstractCard {
                Layout.fillWidth: true
                contentItem: RowLayout {
                    SourceBadge { source: 4; text: i18n("AppImage") }
                    QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.8; text: i18n("AppImages update one by one, and only when you ask, from the AppImages page.") }
                    QQC2.Button { text: i18n("Open AppImages"); onClicked: page.openAppImages() }
                }
            }

            // ---- older news, for reference
            Kirigami.Heading { level: 3; text: i18n("Recent news"); visible: page.updates.news.length > 0 }
            Repeater {
                model: page.updates.news.slice(0, 12)
                delegate: QQC2.ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: Qt.openUrlExternally(modelData.link)
                    contentItem: RowLayout {
                        QQC2.Label { Layout.fillWidth: true; text: modelData.title; elide: Text.ElideRight; font.bold: modelData.manual }
                        QQC2.Label { Layout.fillWidth: true; Layout.preferredWidth: Math.ceil(implicitWidth) + 1; Layout.maximumWidth: Math.ceil(implicitWidth) + 1; elide: Text.ElideMiddle; text: modelData.source + " · " + modelData.date; opacity: 0.6; font: Kirigami.Theme.smallFont }
                    }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: confirm
        title: page.updates.dryRun ? i18n("Dry run") : i18n("Update now?")
        subtitle: i18n("This updates the whole system%1%2.",
                       page.fpKeys.length > 0 ? i18np(", %1 Flatpak item", ", %1 Flatpak items", page.fpKeys.length) : "",
                       page.snKeys.length > 0 ? i18np(", %1 snap", ", %1 snaps", page.snKeys.length) : "")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            // One task: follow it. Several (system, Flatpak, snaps) run side by side, so Activity shows them all.
            const queued = page.updates.updateAll(page.nativeCount, page.fpKeys, page.snKeys, page.takeOver);
            if (queued === 1) applicationWindow().showJob(page.updates.lastJobId());
            else if (queued > 1) applicationWindow().showActivity();
        }
    }
}

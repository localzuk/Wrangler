// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject inventory
    required property QtObject removal
    required property QtObject sourceReview

    // Shown when the user wants to change which source comes first.
    signal openSettings()

    // 0: Free up space, 1: Preferred sources
    property alias currentTab: tabs.currentIndex
    // --page compare:<app name>: that app's comparison, once the list is there.
    function compareByName(name) {
        tabs.currentIndex = 1;
        sourcesTab.pendingCompare = name;
        sourcesTab.itemsChanged();
    }

    title: i18n("Cleanup")
    padding: 0

    // Ticked keys per section, kept here so a rescan does not lose the user's choices.
    property var ticked: ({})
    function isTicked(sectionId, item) {
        const t = ticked[sectionId];
        return t ? t[item.key] === true : item.selected === true;
    }
    function setTicked(sectionId, key, on, section) {
        const t = Object.assign({}, ticked);
        const cur = Object.assign({}, t[sectionId] ?? Object.fromEntries(section.items.map(i => [i.key, i.selected === true])));
        cur[key] = on;
        t[sectionId] = cur;
        ticked = t;
    }
    function selectedKeys(section) {
        return section.items.filter(i => isTicked(section.id, i)).map(i => i.key);
    }
    function selectedSize(section) {
        return section.items.filter(i => isTicked(section.id, i)).reduce((n, i) => n + i.size, 0);
    }

    actions: [
        Kirigami.Action {
            text: i18n("Rescan")
            icon.name: "view-refresh"
            enabled: tabs.currentIndex === 0 ? !page.removal.scanning : !(page.sourceReview?.scanning ?? true) && page.sourceReview.catalogReady
            onTriggered: tabs.currentIndex === 0 ? page.removal.scan() : page.sourceReview.scan()
        }
    ]

    Component.onCompleted: if (removal.sections.length === 0) removal.scan()

    // The source check reads the catalogue for every installed app, so it runs the first time its tab is opened.
    function scanSourcesOnce() {
        if (tabs.currentIndex === 1 && !sourceReview.scanned && !sourceReview.scanning && sourceReview.catalogReady)
            sourceReview.scan();
    }
    Connections {
        target: page.sourceReview
        function onCatalogChanged() { page.scanSourcesOnce(); }
    }

    header: QQC2.TabBar {
        id: tabs
        onCurrentIndexChanged: page.scanSourcesOnce()
        QQC2.TabButton { text: i18n("Free up space") }
        QQC2.TabButton {
            text: (page.sourceReview?.replaceCount ?? 0) > 0
                ? i18nc("tab title, with how many apps are marked to switch", "Preferred sources (%1)", page.sourceReview.replaceCount)
                : i18n("Preferred sources")
        }
    }

    RemovalDialog {
        id: dialog
        inventory: page.inventory
        removal: page.removal
    }

    SourceSwitchDialog {
        id: switchDialog
        sourceReview: page.sourceReview
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        // ---- space that can be given back
        QQC2.ScrollView {
            contentWidth: availableWidth
            // The margins are made by hand below, so the height that scrolls has to count them too, or the end of the
            // last card is cut off.
            contentHeight: spaceList.implicitHeight + Kirigami.Units.largeSpacing * 2
            padding: Kirigami.Units.largeSpacing

            ColumnLayout {
                id: spaceList
                // The scroll view's own padding does not reach this content, so the margins are made here: the same space
                // on the left as on the right.
                x: Kirigami.Units.largeSpacing
                y: Kirigami.Units.largeSpacing
                width: parent.width - Kirigami.Units.largeSpacing * 2
                spacing: Kirigami.Units.largeSpacing

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: page.removal.dryRun
                    type: Kirigami.MessageType.Information
                    text: i18n("Dry-run mode: confirming a cleanup records what would be done. Nothing on this system is changed.")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.7
                    text: i18n("Nothing here is removed until you review it and confirm. Each list is built from what is installed right now.")
                }
                QQC2.BusyIndicator { visible: page.removal.scanning; running: visible }

                Repeater {
                    model: page.removal.sections
                    delegate: Kirigami.AbstractCard {
                        id: card
                        required property var modelData
                        Layout.fillWidth: true
                        readonly property var sec: modelData
                        // Re-evaluated when ticks change.
                        readonly property var keys: { page.ticked; return page.selectedKeys(sec); }
                        readonly property real size: { page.ticked; return page.selectedSize(sec); }

                        contentItem: ColumnLayout {
                            spacing: Kirigami.Units.smallSpacing
                            RowLayout {
                                Kirigami.Heading { level: 3; text: card.sec.title; Layout.fillWidth: true }
                                QQC2.Label {
                                    visible: card.sec.items.length > 0
                                    text: i18n("%1 selected · %2", card.keys.length, Qt.locale().formattedDataSize(card.size))
                                    opacity: 0.7
                                }
                            }
                            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: card.sec.description; opacity: 0.7 }
                            QQC2.Label {
                                visible: card.sec.items.length === 0
                                text: card.sec.emptyText
                                font.italic: true
                            }
                            Repeater {
                                model: card.sec.items.slice(0, 200)
                                delegate: QQC2.CheckDelegate {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    checked: { page.ticked; return page.isTicked(card.sec.id, modelData); }
                                    onToggled: page.setTicked(card.sec.id, modelData.key, checked, card.sec)
                                    contentItem: RowLayout {
                                        Layout.leftMargin: Kirigami.Units.gridUnit * 2
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            QQC2.Label { Layout.fillWidth: true; text: modelData.name + (modelData.version ? "  " + modelData.version : ""); elide: Text.ElideRight; font.bold: true }
                                            QQC2.Label { Layout.fillWidth: true; text: modelData.detail ?? ""; elide: Text.ElideRight; opacity: 0.7; font: Kirigami.Theme.smallFont }
                                        }
                                        QQC2.Label { text: Qt.locale().formattedDataSize(modelData.size); opacity: 0.7 }
                                    }
                                }
                            }
                            QQC2.Label {
                                visible: card.sec.items.length > 200
                                opacity: 0.7
                                text: i18n("… and %1 more", card.sec.items.length - 200)
                            }
                            RowLayout {
                                visible: card.sec.items.length > 0
                                QQC2.Button {
                                    text: i18n("Select all")
                                    flat: true
                                    onClicked: card.sec.items.forEach(i => page.setTicked(card.sec.id, i.key, true, card.sec))
                                }
                                QQC2.Button {
                                    text: i18n("Select none")
                                    flat: true
                                    onClicked: card.sec.items.forEach(i => page.setTicked(card.sec.id, i.key, false, card.sec))
                                }
                                Item { Layout.fillWidth: true }
                                QQC2.Button {
                                    text: i18n("Review and remove…")
                                    icon.name: "edit-delete"
                                    enabled: card.keys.length > 0
                                    onClicked: dialog.openSection(card.sec.id, card.keys, card.sec.title)
                                }
                            }
                        }
                    }
                }
            }
        }

        // ---- apps installed from a source ranked lower than one that also has them
        SourcesTab {
            id: sourcesTab
            sourceReview: page.sourceReview
            onOpenSettings: page.openSettings()
            onReview: switchDialog.openReview()
        }
    }
}

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Cleanup → Preferred sources: apps installed from a source the user ranks lower (in Settings) than another source
// that has them too. Each is marked Replace or Keep; the ones marked Replace are switched together, after a review.
// The list scrolls; the bar with Replace all, Keep all and Review and switch stays fixed below it, always in view.
ColumnLayout {
    id: tab
    spacing: 0

    required property QtObject sourceReview
    signal openSettings()
    signal review()

    function openCompare(key) {
        applicationWindow().pageStack.push(comparePage, {sourceReview: tab.sourceReview, itemKey: key});
    }
    // --page compare:<app name> (screenshots, development): open that app's comparison once the list has it.
    property string pendingCompare: ""
    onItemsChanged: {
        if (pendingCompare === "") return;
        const found = items.find(i => i.name === pendingCompare);
        if (found) { pendingCompare = ""; Qt.callLater(() => openCompare(found.key)); }
    }
    Component { id: comparePage; SourceComparePage {} }

    // Guarded: the page outlives the controller for a moment when the window closes.
    readonly property var items: sourceReview?.items ?? []
    readonly property int replaceCount: sourceReview?.replaceCount ?? 0
    readonly property int keepCount: items.length - replaceCount
    readonly property var order: applicationWindow()?.installer?.preferences?.sourceOrder ?? []

    QQC2.ScrollView {
        id: scroll
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentWidth: availableWidth
        // The column is placed inside a margin by hand, so the height that scrolls has to count that margin too.
        contentHeight: list.implicitHeight + Kirigami.Units.largeSpacing * 2

        ColumnLayout {
            id: list
            x: Kirigami.Units.largeSpacing
            y: Kirigami.Units.largeSpacing
            width: scroll.availableWidth - Kirigami.Units.largeSpacing * 2
            spacing: Kirigami.Units.largeSpacing

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: tab.sourceReview?.dryRun ?? false
                type: Kirigami.MessageType.Information
                text: i18n("Dry-run mode: confirming a switch records what would be done. Nothing on this system is changed.")
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                text: i18n("Apps installed from a source you rank lower than another source that has them too. Mark each one Replace or Keep; nothing changes until you review and confirm. What you keep is remembered, and asked about again only if your preferred source changes.")
            }
            RowLayout {
                Layout.fillWidth: true
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: i18n("Your order: %1", tab.order.join(" → "))
                }
                QQC2.Button {
                    text: i18n("Change in Settings…")
                    icon.name: "configure"
                    flat: true
                    onClicked: tab.openSettings()
                }
            }

            Kirigami.PlaceholderMessage {
                Layout.fillWidth: true
                visible: !(tab.sourceReview?.catalogReady ?? true)
                icon.name: "view-list-details"
                text: i18n("The catalogue is not ready yet")
                explanation: i18n("Wrangler needs its catalogue to know which other sources have your apps. This list fills in once it is built.")
            }
            RowLayout {
                visible: tab.sourceReview?.scanning ?? false
                QQC2.BusyIndicator { running: parent.visible }
                QQC2.Label { text: i18n("Looking up where else each installed app is available…") }
            }
            Kirigami.PlaceholderMessage {
                Layout.fillWidth: true
                visible: (tab.sourceReview?.catalogReady ?? false) && (tab.sourceReview?.scanned ?? false) && !tab.sourceReview.scanning && tab.items.length === 0
                icon.name: "checkmark"
                text: i18n("Every app comes from the source you prefer")
                explanation: i18n("Or from the best one that has it.")
            }

            // ---- the list
            Repeater {
                model: tab.items
                delegate: Kirigami.AbstractCard {
                    id: card
                    required property var modelData
                    Layout.fillWidth: true
                    readonly property bool replace: modelData.choice === "replace"
                    // Both copies compared, on a page opened on top of this one: Back returns here, scrolled where it was.
                    showClickFeedback: true
                    hoverEnabled: true
                    Accessible.name: i18n("Compare the two copies of %1", modelData.name)
                    onClicked: tab.openCompare(modelData.key)

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        AppIcon { iconSource: card.modelData.icon; Layout.alignment: Qt.AlignTop }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing
                            RowLayout {
                                Layout.fillWidth: true
                                QQC2.Label {
                                    text: card.modelData.name
                                    font.bold: true
                                    elide: Text.ElideRight
                                    Layout.maximumWidth: Kirigami.Units.gridUnit * 16
                                }
                                QQC2.Label {
                                    visible: card.modelData.kept
                                    text: i18nc("the user chose to keep this app where it is", "kept")
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                }
                                Item { Layout.fillWidth: true }
                            }
                            RowLayout {
                                spacing: Kirigami.Units.smallSpacing
                                SourceBadge { source: card.modelData.from; text: card.modelData.fromName }
                                QQC2.Label { text: card.modelData.installedVersion; opacity: 0.7; font: Kirigami.Theme.smallFont; visible: text.length > 0 }
                                Kirigami.Icon {
                                    source: "go-next"
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                    Accessible.name: i18n("would become")
                                }
                                SourceBadge { source: card.modelData.to; text: card.modelData.toName }
                                QQC2.Label {
                                    text: (card.modelData.targetVersion || i18nc("version", "version unknown"))
                                          + (card.modelData.leftover ? "  " + i18nc("the preferred copy is on this system already", "(installed)")
                                                                     : (card.modelData.origin ? "  (" + card.modelData.origin + ")" : ""))
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                }
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                visible: card.modelData.categoryRule
                                wrapMode: Text.Wrap
                                opacity: 0.7
                                font: Kirigami.Theme.smallFont
                                text: i18n("Your order for this kind of app: %1", card.modelData.orderText)
                            }
                            Repeater {
                                model: card.modelData.notes
                                delegate: RowLayout {
                                    required property string modelData
                                    Layout.fillWidth: true
                                    spacing: Kirigami.Units.smallSpacing
                                    Kirigami.Icon {
                                        source: "dialog-warning"
                                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                        Layout.alignment: Qt.AlignTop
                                    }
                                    QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; font: Kirigami.Theme.smallFont; text: modelData }
                                }
                            }
                        }
                        // Replace or Keep: one of the two is always chosen.
                        RowLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 0
                            QQC2.Button {
                                text: i18n("Replace")
                                icon.name: "exchange-positions"
                                checkable: true
                                checked: card.replace
                                flat: !card.replace // the choice not taken recedes, so the one taken reads at a glance
                                Accessible.name: i18n("Replace %1 with the %2 version", card.modelData.name, card.modelData.toName)
                                onClicked: tab.sourceReview.setChoice(card.modelData.key, "replace")
                            }
                            QQC2.Button {
                                text: i18n("Keep")
                                icon.name: "dialog-ok"
                                checkable: true
                                checked: !card.replace
                                flat: card.replace
                                Accessible.name: i18n("Keep the %1 version of %2", card.modelData.fromName, card.modelData.name)
                                onClicked: tab.sourceReview.setChoice(card.modelData.key, "keep")
                            }
                        }
                    }
                }
            }

        }
    }

    // ---- what to do with them: outside the scrolling list, so it never runs off the bottom of the window
    Kirigami.Separator {
        Layout.fillWidth: true
        visible: footer.visible
    }
    RowLayout {
        id: footer
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.largeSpacing
        visible: tab.items.length > 0
        spacing: Kirigami.Units.smallSpacing
        QQC2.Button { text: i18n("Replace all"); flat: true; onClicked: tab.sourceReview.setAll("replace") }
        QQC2.Button { text: i18n("Keep all"); flat: true; onClicked: tab.sourceReview.setAll("keep") }
        QQC2.Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            opacity: 0.7
            text: i18n("%1 to replace · %2 to keep", tab.replaceCount, tab.keepCount)
        }
        QQC2.Button {
            text: i18n("Review and switch…")
            icon.name: "exchange-positions"
            enabled: tab.replaceCount > 0 && !(tab.sourceReview?.scanning ?? true)
            onClicked: tab.review()
        }
    }
}

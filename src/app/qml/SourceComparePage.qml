// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Cleanup → Preferred sources → one app: the copy you have next to the one you would switch to, fact by fact, with why
// Wrangler thinks they are the same app, what installing the new one would bring in and what removing the old one
// would take away. Back returns to the list where it was.
Kirigami.ScrollablePage {
    id: page

    required property QtObject sourceReview
    // Not "refKey": the app's own page uses that name, and opening it from here should come back here.
    required property string itemKey

    readonly property var c: sourceReview?.comparison ?? ({})
    readonly property bool ready: c.key === itemKey
    readonly property var had: c.old ?? ({})
    readonly property var gets: c.new ?? ({})
    readonly property var plan: c.plan ?? ({})
    readonly property var removal: c.removal ?? ({})
    property bool fullDescriptions: false
    property bool longDescriptions: false // set once either is taller than the space it gets
    readonly property bool sure: c.matchedBy === "appstream" || c.matchedBy === "launcher"

    title: ready ? i18n("Compare %1", c.name) : i18n("Compare")

    Component.onCompleted: sourceReview.compare(itemKey)

    function choose(choice) {
        sourceReview.setChoice(itemKey, choice);
        applicationWindow().pageStack.pop();
    }

    actions: [
        Kirigami.Action {
            text: i18n("Replace")
            icon.name: "exchange-positions"
            checkable: true
            checked: page.c.choice === "replace"
            enabled: page.ready
            onTriggered: page.choose("replace")
        },
        Kirigami.Action {
            text: i18n("Keep")
            icon.name: "dialog-ok"
            checkable: true
            checked: page.c.choice === "keep"
            enabled: page.ready
            onTriggered: page.choose("keep")
        },
        Kirigami.Action {
            text: i18n("Installed app's page")
            icon.name: "documentinfo"
            enabled: page.ready
            onTriggered: applicationWindow().openDetail(page.itemKey, 0, false)
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        QQC2.BusyIndicator { visible: !page.ready; running: visible; Layout.alignment: Qt.AlignHCenter }

        // ---- why these two are thought to be one app
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.ready
            type: page.sure ? Kirigami.MessageType.Positive
                : page.c.matchedBy === "name" ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
            text: page.c.matchText ?? ""
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: page.ready && page.c.detailsLoaded === true
            wrapMode: Text.Wrap
            opacity: 0.8
            text: (page.c.differsCount ?? 0) > 0
                ? i18np("%2 of the facts below agree and %1 differs.", "%2 of the facts below agree and %1 differ.", page.c.differsCount, page.c.sameCount ?? 0)
                : i18n("%1 of the facts below agree and none differ.", page.c.sameCount ?? 0)
        }

        // ---- the two copies
        RowLayout {
            Layout.fillWidth: true
            visible: page.ready
            spacing: Kirigami.Units.largeSpacing
            Repeater {
                model: [
                    { title: i18n("You have"), side: page.had },
                    { title: i18n("You would get"), side: page.gets }
                ]
                delegate: Kirigami.AbstractCard {
                    id: head
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        AppIcon { iconSource: head.modelData.side.icon ?? ""; size: Kirigami.Units.iconSizes.large }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing
                            QQC2.Label { text: head.modelData.title; opacity: 0.7; font: Kirigami.Theme.smallFont }
                            QQC2.Label { Layout.fillWidth: true; text: head.modelData.side.name ?? ""; font.bold: true; elide: Text.ElideRight }
                            RowLayout {
                                SourceBadge { source: head.modelData.side.source ?? 0; text: head.modelData.side.sourceName ?? "" }
                                QQC2.Label { text: head.modelData.side.version || i18nc("version", "version unknown") }
                            }
                        }
                    }
                }
            }
        }

        // ---- fact by fact
        Kirigami.Heading { level: 3; text: i18n("Side by side"); visible: page.ready }
        Repeater {
            model: page.ready ? page.c.rows : []
            delegate: ColumnLayout {
                id: fact
                required property var modelData
                required property int index
                Layout.fillWidth: true
                spacing: 0
                readonly property bool differs: modelData.state === "differs" || modelData.state === "older"
                Kirigami.Separator { Layout.fillWidth: true; visible: fact.index > 0; opacity: 0.5 }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.smallSpacing
                    Layout.bottomMargin: Kirigami.Units.smallSpacing
                    spacing: Kirigami.Units.largeSpacing
                    QQC2.Label {
                        text: fact.modelData.label
                        font.bold: true
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 7
                        Layout.alignment: Qt.AlignTop
                    }
                    Repeater {
                        model: [fact.modelData.old, fact.modelData.new]
                        delegate: QQC2.Label {
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.alignment: Qt.AlignTop
                            wrapMode: Text.WrapAnywhere
                            text: modelData.length > 0 ? modelData : i18nc("a fact one copy does not state", "not stated")
                            opacity: modelData.length > 0 ? 1 : 0.5
                            font.italic: modelData.length === 0
                            color: fact.differs ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                        }
                    }
                    Kirigami.Icon {
                        readonly property var look: ({
                            same: ["dialog-ok", i18n("These agree")],
                            differs: ["dialog-warning", i18n("These differ")],
                            older: ["dialog-warning", i18n("The new copy is older")],
                            newer: ["go-up", i18n("The new copy is newer")],
                            missing: ["question", i18n("One copy does not say, so this cannot be compared")],
                            info: ["", ""]
                        })[fact.modelData.state] ?? ["", ""]
                        source: look[0]
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        Layout.alignment: Qt.AlignTop
                        Accessible.name: look[1]
                        QQC2.ToolTip.text: look[1]
                        QQC2.ToolTip.visible: tipArea.containsMouse && look[1] !== ""
                        MouseArea { id: tipArea; anchors.fill: parent; hoverEnabled: true }
                    }
                }
            }
        }

        // ---- what each copy says about itself
        Kirigami.Heading { level: 3; text: i18n("Descriptions"); visible: page.ready }
        QQC2.BusyIndicator { visible: page.ready && page.c.detailsLoaded !== true; running: visible }
        RowLayout {
            Layout.fillWidth: true
            visible: page.ready && page.c.detailsLoaded === true
            spacing: Kirigami.Units.largeSpacing
            Repeater {
                model: [page.had, page.gets]
                delegate: QQC2.Label {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    wrapMode: Text.Wrap
                    textFormat: Text.RichText
                    text: modelData.description || modelData.summary || i18n("No description in the catalogue.")
                    opacity: modelData.description ? 1 : 0.6
                    // Long store blurbs would push what switching does off the screen: a few lines until asked.
                    Layout.maximumHeight: page.fullDescriptions ? Number.POSITIVE_INFINITY : Kirigami.Units.gridUnit * 6
                    clip: true
                    onImplicitHeightChanged: if (implicitHeight > Kirigami.Units.gridUnit * 6) page.longDescriptions = true
                }
            }
        }
        QQC2.Button {
            visible: page.ready && page.c.detailsLoaded === true && page.longDescriptions
            flat: true
            icon.name: page.fullDescriptions ? "go-up" : "go-down"
            text: page.fullDescriptions ? i18n("Show less") : i18n("Show full descriptions")
            onClicked: page.fullDescriptions = !page.fullDescriptions
        }

        // ---- what installing the new copy would bring in
        Kirigami.Heading {
            level: 3
            visible: page.ready
            text: page.c.leftover === true ? i18n("The %1 copy", page.gets.sourceName ?? "")
                                           : i18n("Installing the %1 copy", page.gets.sourceName ?? "")
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: page.ready && page.c.leftover === true
            wrapMode: Text.Wrap
            text: i18n("It is installed already, so nothing is installed: switching only removes the old copy.")
        }
        RowLayout {
            visible: page.ready && page.c.planLoaded !== true
            QQC2.BusyIndicator { running: parent.visible }
            QQC2.Label { text: i18n("Asking the package manager what it would do…") }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.c.planLoaded === true && page.plan.ok !== true
            type: Kirigami.MessageType.Error
            text: page.plan.error || i18n("It cannot be installed from here right now.")
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: page.c.planLoaded === true && page.plan.ok === true && page.c.leftover !== true
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("About %1 to download, %2 on disk. %3 new, %4 upgraded along the way.",
                           Qt.locale().formattedDataSize(page.plan.downloadBytes ?? 0),
                           page.plan.sizeUnknown ? i18n("an unknown amount") : Qt.locale().formattedDataSize(Math.abs(page.plan.deltaBytes ?? 0)),
                           page.plan.newCount ?? 0, page.plan.upgradeCount ?? 0)
            }
            RowLayout {
                Kirigami.Icon {
                    source: (page.plan.sandbox ?? {}).level === "sandboxed" ? "security-high" : (page.plan.sandbox ?? {}).level === "partial" ? "security-medium" : "security-low"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                }
                QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: (page.plan.sandbox ?? {}).text ?? "" }
            }
            PermissionList {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                visible: entries.length > 0
                compact: true
                entries: (page.plan.sandbox ?? {}).entries ?? []
            }
            Repeater {
                model: page.plan.warnings ?? []
                delegate: Kirigami.InlineMessage {
                    required property string modelData
                    Layout.fillWidth: true
                    visible: modelData.length > 0
                    type: Kirigami.MessageType.Warning
                    text: modelData
                }
            }
            Repeater {
                model: (page.plan.items ?? []).slice(0, 15)
                delegate: QQC2.Label {
                    required property var modelData
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font: Kirigami.Theme.smallFont
                    text: "• " + modelData.name + "  " + (modelData.oldVersion ? modelData.oldVersion + " → " : "") + modelData.version
                        + (modelData.state === "upgrade" ? i18nc("package list suffix", " (upgrade)") : "")
                }
            }
            QQC2.Label {
                visible: (page.plan.items ?? []).length > 15
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18n("… and %1 more", (page.plan.items ?? []).length - 15)
            }
        }

        // ---- what removing the old copy would take away
        Kirigami.Heading { level: 3; text: i18n("Removing the %1 copy", page.had.sourceName ?? ""); visible: page.ready }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.ready && page.removal.ok !== true
            type: Kirigami.MessageType.Warning
            text: page.removal.blocked
                ? i18n("It cannot be removed: %1.", (page.removal.blockers ?? []).map(b => i18n("%1 needs %2", b.name, b.needs)).join(", "))
                : (page.removal.message || i18n("It cannot be removed from here."))
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: page.ready && page.removal.ok === true
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18np("Frees about %2. %1 item is removed with what only it used:", "Frees about %2. %1 items are removed with what only they used:",
                            page.removal.count ?? 0, Qt.locale().formattedDataSize(page.removal.freedSize ?? 0))
            }
            Repeater {
                model: (page.removal.items ?? []).slice(0, 15)
                delegate: QQC2.Label {
                    required property var modelData
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font: Kirigami.Theme.smallFont
                    text: "• " + modelData.name + (modelData.version ? "  " + modelData.version : "")
                }
            }
            QQC2.Label {
                visible: (page.removal.items ?? []).length > 15
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18n("… and %1 more", (page.removal.items ?? []).length - 15)
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18n("Settings and data the old copy stored are not moved to the new one.")
            }
        }
    }
}

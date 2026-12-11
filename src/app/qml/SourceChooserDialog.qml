// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Pick where to get an app from. Each source shows what installing it really does: what is new, how much is
// downloaded, how much disk it takes, and how sandboxed it is, computed by that source's own tool.
Kirigami.Dialog {
    id: dialog

    required property QtObject installer
    required property QtObject removal

    property var app: ({})
    property var plans: ({})           // memberKey -> plan
    property string detailKey: ""      // member whose items/graph are expanded
    property bool showGraph: true
    property var consent: ({})         // memberKey -> true when the user accepted a classic snap
    property var reviewed: ({})        // memberKey -> true when the user says they read the AUR recipe
    property var reviews: null         // what ODRS said about this app (see InstallController::loadReviews), or null
    property bool reviewsLoading: false

    function openFor(appMap) {
        app = appMap;
        plans = {};
        detailKey = "";
        consent = {};
        reviewed = {};
        reviews = null;
        reviewsLoading = false;
        installer.planApp(appMap.key);
        if ((appMap.steamId ?? "") !== "") installer.wantDescription(appMap.steamId);
        open();
    }
    function member(key) { return app.members.find(m => m.key === key); }

    MatchReportDialog {
        id: matchDialog
        installer: dialog.installer
        onApplied: dialog.close() // the card it showed has changed
    }
    readonly property var installedMember: (app.members ?? []).find(m => m.installed)

    Connections {
        target: dialog.installer
        function onDescriptionReady(appid, text) {
            if (appid === dialog.app.steamId) dialog.app = Object.assign({}, dialog.app, { summary: text });
        }
        function onReviewsReady(appKey, data) {
            if (appKey !== dialog.app.key) return;
            dialog.reviews = data;
            dialog.reviewsLoading = false;
        }
        function onPlanReady(appKey, memberKey, plan) {
            if (appKey !== dialog.app.key) return;
            const p = Object.assign({}, dialog.plans);
            p[memberKey] = plan;
            dialog.plans = p;
            if (plan.ok && plan.launcher === undefined && (dialog.detailKey === "" || plan.review !== undefined)) {
                // An AUR recipe is shown first, because reading it is the point.
                dialog.detailKey = memberKey;
                dialog.installer.showPlanGraph(memberKey);
            }
        }
    }

    title: app.name ?? ""
    padding: Kirigami.Units.largeSpacing
    preferredWidth: Kirigami.Units.gridUnit * 52
    preferredHeight: Kirigami.Units.gridUnit * 36
    standardButtons: Kirigami.Dialog.Close

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        // Opaque, so the page behind the dialog (its app icons) never shows through gaps between the cards.
        Rectangle { anchors.fill: parent; z: -1; color: Kirigami.Theme.backgroundColor }

        QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: dialog.app.summary ?? ""; opacity: 0.8 }

        // First what the app is, as in an app store: screenshots, the long description and links. Then, below, where
        // to get it from and what each source would really do.
        AppDetailsView {
            Layout.fillWidth: true
            readonly property var snapMember: (dialog.app.members ?? []).find(m => m.source === 3)
            visible: (dialog.app.appstreamId ?? "") !== "" || snapName !== ""
            service: applicationWindow().appDetails
            requestKey: "browse:" + (dialog.app.key ?? "")
            appstreamId: dialog.visible ? (dialog.app.appstreamId ?? "") : ""
            snapName: dialog.visible && snapMember !== undefined ? snapMember.ref : ""
            // Flathub's text for an app only Flathub offers; otherwise the distribution's.
            preferFlatpak: (dialog.app.members ?? []).every(m => m.source !== 0)
        }
        Kirigami.Heading {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            level: 2
            text: (dialog.app.members ?? []).length > 1 ? i18n("Where to get it") : i18n("Install")
        }
        QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; visible: text !== ""; text: dialog.app.note ?? ""; opacity: 0.6; font: Kirigami.Theme.smallFont }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.installer.dryRun
            type: Kirigami.MessageType.Information
            text: i18n("Dry-run mode: installing only records what would be done.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.app.uncertain === true
            type: Kirigami.MessageType.Warning
            text: i18n("Some of these were matched by name only (marked ?). If one is a different app, use the flag beside its source.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.installedMember !== undefined && dialog.installedMember.updateAvailable !== true
            type: Kirigami.MessageType.Positive
            text: dialog.installedMember ? i18n("Already installed from %1. Installing from another source offers to switch: the new one goes in first, the old one is removed only after it works.", dialog.installedMember.sourceName) : ""
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.installedMember !== undefined && dialog.installedMember.updateAvailable === true
            type: Kirigami.MessageType.Information
            text: dialog.installedMember ? i18n("You have version %1 from the AUR; version %2 is available. Read the recipe below (it shows what changed since you last approved it), then update. The build runs in a terminal you can see.",
                                                dialog.installedMember.installedVersion ?? "", dialog.installedMember.version ?? "") : ""
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.app.newerElsewhere === true
            type: Kirigami.MessageType.Warning
            text: i18n("This is not an update. You have version %1 installed from %2; version %3 exists only as %4. Switching changes the format you use, and the %2 copy is removed once the new one works. Your %2 copy will keep getting its own updates.",
                       dialog.app.installedVersion ?? "", dialog.app.installedSourceName ?? "", dialog.app.newerVersion ?? "", dialog.app.newerSourceName ?? "")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.largeSpacing
            Repeater {
                model: dialog.app.members ?? []
                delegate: Kirigami.AbstractCard {
                    id: col
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    readonly property var plan: dialog.plans[modelData.key]
                    readonly property bool classic: plan !== undefined && plan.classic === true
                    readonly property bool aur: plan !== undefined && plan.review !== undefined
                    readonly property bool game: modelData.source === 5 // installed by its launcher
                    readonly property bool readIt: dialog.reviewed[modelData.key] === true
                    readonly property bool accepted: dialog.consent[modelData.key] === true
                    readonly property bool canInstall: plan !== undefined && plan.ok === true && (!modelData.installed || modelData.updateAvailable === true)
                        && !(plan.needsHelper === true) && (!classic || accepted) && (!aur || readIt)

                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.smallSpacing
                        RowLayout {
                            SourceBadge { source: col.modelData.source; text: col.modelData.sourceName + (col.modelData.confidence < 1 ? " ?" : "") }
                            QQC2.Label { visible: col.modelData.recommended; text: i18n("★ your preference") ; font: Kirigami.Theme.smallFont }
                            Item { Layout.fillWidth: true }
                            QQC2.ToolButton {
                                visible: (dialog.app.members ?? []).length > 1
                                icon.name: "flag"
                                display: QQC2.AbstractButton.IconOnly
                                text: i18n("Not the same app? Show it separately and report it")
                                Accessible.name: i18n("%1 is not the same app", col.modelData.sourceName)
                                QQC2.ToolTip.text: text
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                onClicked: matchDialog.openNotSame(dialog.app, col.modelData)
                            }
                            QQC2.Label {
                                visible: col.modelData.installed
                                text: col.modelData.updateAvailable === true ? i18n("Installed %1", col.modelData.installedVersion) : i18n("Installed ✓")
                                opacity: 0.7
                            }
                        }
                        QQC2.Label { text: col.modelData.version ? i18n("Version %1", col.modelData.version) : ""; visible: text.length > 0; opacity: 0.7 }
                        QQC2.Label {
                            Layout.fillWidth: true
                            visible: col.modelData.newerThanInstalled === true
                            wrapMode: Text.Wrap
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.neutralTextColor
                            text: i18n("Newer than your installed version, but a different format")
                        }
                        QQC2.Label { text: col.modelData.origin ? i18n("From %1", col.modelData.origin) : ""; visible: text.length > 0; opacity: 0.7; font: Kirigami.Theme.smallFont }
                        Kirigami.Separator { Layout.fillWidth: true }

                        QQC2.BusyIndicator { visible: col.plan === undefined; running: visible; Layout.alignment: Qt.AlignHCenter }
                        QQC2.Label {
                            Layout.fillWidth: true
                            visible: col.plan !== undefined && !col.plan.ok
                            wrapMode: Text.Wrap
                            color: Kirigami.Theme.negativeTextColor
                            text: col.plan ? col.plan.error : ""
                        }
                        ColumnLayout {
                            visible: col.plan !== undefined && col.plan.ok === true
                            spacing: Kirigami.Units.smallSpacing
                            QQC2.Label {
                                Layout.fillWidth: true
                                visible: !col.game
                                wrapMode: Text.Wrap
                                font.bold: true
                                text: col.plan ? i18np("Adds %1 item", "Adds %1 items", col.plan.newCount) + (col.plan.upgradeCount > 0 ? i18np(", upgrades %1", ", upgrades %1", col.plan.upgradeCount) : "") : ""
                            }
                            QQC2.Label { visible: !col.game; text: col.plan ? (col.plan.sizeUnknown ? i18n("Download and size: known only after the build") : i18n("Download: %1", Qt.locale().formattedDataSize(col.plan.downloadBytes))) : "" }
                            QQC2.Label { visible: !col.game && col.plan && !col.plan.sizeUnknown; text: col.plan ? i18n("Disk space: %1%2", col.plan.deltaBytes >= 0 ? "+" : "−", Qt.locale().formattedDataSize(Math.abs(col.plan.deltaBytes))) : "" }
                            RowLayout {
                                Kirigami.Icon {
                                    source: col.plan ? (col.plan.sandbox.level === "sandboxed" ? "security-high" : col.plan.sandbox.level === "partial" ? "security-medium" : "security-low") : ""
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                }
                                QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: col.plan ? col.plan.sandbox.text : "" }
                            }
                            // A Flatpak's permissions one per line with an icon; other sources' notes as before.
                            PermissionList {
                                Layout.fillWidth: true
                                Layout.leftMargin: Kirigami.Units.largeSpacing
                                visible: entries.length > 0
                                compact: true
                                entries: col.plan && col.plan.sandbox.entries !== undefined ? col.plan.sandbox.entries : []
                            }
                            Repeater {
                                model: col.plan && col.plan.sandbox.entries === undefined ? col.plan.sandbox.permissions : []
                                delegate: QQC2.Label { required property string modelData; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "• " + modelData; opacity: 0.8; font: Kirigami.Theme.smallFont; Layout.leftMargin: Kirigami.Units.largeSpacing }
                            }
                            Repeater {
                                model: col.plan ? col.plan.warnings : []
                                delegate: QQC2.Label {
                                    required property string modelData
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: "⚠ " + modelData
                                    color: Kirigami.Theme.neutralTextColor
                                    font: Kirigami.Theme.smallFont
                                }
                            }
                            QQC2.CheckBox {
                                visible: col.aur
                                text: i18n("I have read the recipe below")
                                checked: col.readIt
                                onToggled: { const r = Object.assign({}, dialog.reviewed); r[col.modelData.key] = checked; dialog.reviewed = r; }
                            }
                            QQC2.CheckBox {
                                visible: col.classic
                                text: i18n("I understand it is not sandboxed")
                                checked: col.accepted
                                onToggled: { const c = Object.assign({}, dialog.consent); c[col.modelData.key] = checked; dialog.consent = c; }
                            }
                            QQC2.Button {
                                visible: !col.game
                                text: dialog.detailKey === col.modelData.key ? i18n("Hide details") : i18n("Show what gets added")
                                flat: true
                                icon.name: "view-list-tree"
                                onClicked: {
                                    dialog.detailKey = dialog.detailKey === col.modelData.key ? "" : col.modelData.key;
                                    if (dialog.detailKey !== "") dialog.installer.showPlanGraph(dialog.detailKey);
                                }
                            }
                        }
                        Item { Layout.fillHeight: true }
                        QQC2.Button {
                            Layout.fillWidth: true
                            text: col.modelData.installed && col.modelData.updateAvailable === true
                                ? (dialog.installer.dryRun ? i18n("Dry run: update in a terminal") : i18n("Update to %1 in a terminal", col.modelData.version))
                                : col.modelData.installed ? i18n("Installed") : (col.aur ? (dialog.installer.dryRun ? i18n("Dry run: build in a terminal") : i18n("Build in a terminal"))
                                : col.game ? i18n("Install in Steam")
                                : (dialog.installedMember ? i18n("Switch to %1", col.modelData.sourceName) : (dialog.installer.dryRun ? i18n("Dry run") : i18n("Install"))))
                            icon.name: dialog.installedMember ? "exchange-positions" : "download"
                            highlighted: col.modelData.recommended
                            enabled: col.canInstall
                            onClicked: {
                                if (col.game) {
                                    if (dialog.installer.dryRun)
                                        applicationWindow().showPassiveNotification(i18n("Dry run: Steam was not asked to install anything."));
                                    else if (applicationWindow().gamesModel.installSteam(col.modelData.ref, col.modelData.variant))
                                        dialog.close();
                                    return;
                                }
                                const id = col.aur
                                    ? dialog.installer.installAur(col.modelData.key, col.readIt)
                                    : (dialog.installedMember
                                       ? dialog.installer.switchSource(col.modelData.key, dialog.installedMember.installedKey, col.accepted)
                                       : dialog.installer.install(col.modelData.key, col.accepted, true));
                                if (id > 0) { dialog.close(); applicationWindow().showJob(id); }
                            }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            visible: col.plan !== undefined && col.plan.needsHelper === true
                            wrapMode: Text.Wrap
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.neutralTextColor
                            text: i18n("The Wrangler helper is not installed, so pacman changes cannot be made from here.")
                        }
                    }
                }
            }
        }


        // AUR: the recipe itself. Everything the build will run is here.
        ColumnLayout {
            Layout.fillWidth: true
            readonly property var plan: dialog.plans[dialog.detailKey]
            visible: plan !== undefined && plan.review !== undefined
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Heading { level: 3; text: i18n("Read the recipe before building") }
            QQC2.Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: parent.plan && parent.plan.review ? i18n("From %1 · %2. %3", parent.plan.review.maintainer || i18n("nobody (orphaned)"), parent.plan.review.details, parent.plan.review.previouslyReviewed ? i18n("You approved an earlier version of it.") : i18n("You have not seen this recipe before.")) : ""
                opacity: 0.8
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: parent.plan !== undefined && parent.plan.review !== undefined && parent.plan.review.changedSinceReview === true
                type: Kirigami.MessageType.Warning
                text: i18n("This recipe changed since you last approved it. These are the changes:")
            }
            QQC2.TextArea {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 10
                visible: parent.plan !== undefined && parent.plan.review !== undefined && parent.plan.review.changedSinceReview === true
                readOnly: true
                text: parent.plan && parent.plan.review ? parent.plan.review.diff : ""
                font.family: "monospace"
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                wrapMode: Text.WrapAnywhere
                Accessible.name: i18n("Changes to the recipe since you last approved it")
            }
            Repeater {
                model: parent.plan && parent.plan.review ? parent.plan.review.findings : []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        source: modelData.severity === 2 ? "dialog-error" : modelData.severity === 1 ? "dialog-warning" : "dialog-information"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        Accessible.name: modelData.severity === 2 ? i18n("Serious") : modelData.severity === 1 ? i18n("Warning") : i18n("Note")
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAnywhere
                        text: (modelData.line > 0 ? i18n("Line %1: ", modelData.line) : "") + modelData.message + (modelData.excerpt ? "  —  " + modelData.excerpt : "")
                        color: modelData.severity === 2 ? Kirigami.Theme.negativeTextColor : modelData.severity === 1 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
                    }
                }
            }
            Kirigami.Heading { level: 4; text: i18n("Needs"); visible: parent.plan !== undefined && parent.plan.review !== undefined && parent.plan.dependencies.length > 0 }
            Flow {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: parent.parent.plan && parent.parent.plan.dependencies ? parent.parent.plan.dependencies : []
                    delegate: Kirigami.Chip {
                        required property var modelData
                        text: modelData.name + " · " + (modelData.state === "installed" ? i18n("installed") : modelData.state === "repo" ? i18n("from the repositories") : modelData.state === "aur" ? i18n("from the AUR too") : i18n("not found"))
                        checkable: false
                        closable: false
                        opacity: modelData.state === "installed" ? 0.6 : 1
                    }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7; font: Kirigami.Theme.smallFont
                text: i18n("The helper (%1) builds this as you, in a terminal you can see, and asks for your password there. Its own review prompt stays on.", parent.plan ? parent.plan.helper : "")
            }
            Kirigami.Heading { level: 4; text: i18n("PKGBUILD") }
            QQC2.TextArea {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 16
                readOnly: true
                text: parent.plan && parent.plan.review ? parent.plan.review.pkgbuild : ""
                font.family: "monospace"
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                wrapMode: Text.WrapAnywhere
                Accessible.name: i18n("The PKGBUILD recipe")
            }
            Kirigami.Heading { level: 4; text: i18n("Install script (%1): runs as root", parent.plan && parent.plan.review ? parent.plan.review.installFile : ""); visible: parent.plan !== undefined && parent.plan.review !== undefined && parent.plan.review.installScript.length > 0 }
            QQC2.TextArea {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 8
                visible: parent.plan !== undefined && parent.plan.review !== undefined && parent.plan.review.installScript.length > 0
                readOnly: true
                text: parent.plan && parent.plan.review ? parent.plan.review.installScript : ""
                font.family: "monospace"
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                wrapMode: Text.WrapAnywhere
                Accessible.name: i18n("The install script")
            }
            // Other files the build uses from the package's own repository (patches, scripts, more install scripts).
            Repeater {
                model: parent.plan && parent.plan.review && parent.plan.review.extraFiles ? parent.plan.review.extraFiles : []
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Kirigami.Heading { level: 4; text: modelData.name }
                    QQC2.TextArea {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Kirigami.Units.gridUnit * 8
                        readOnly: true
                        text: modelData.content
                        font.family: "monospace"
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        wrapMode: Text.WrapAnywhere
                        Accessible.name: i18n("The file %1 from the package repository", modelData.name)
                    }
                }
            }
        }

        // What people say about the app, from ODRS. Only fetched when asked for: it names the app to a server.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.installer.ratingsEnabled && dialog.app.hasReviews === true
            spacing: Kirigami.Units.smallSpacing
            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading { level: 4; text: i18n("Ratings and reviews") }
                StarRating {
                    visible: dialog.app.ratingCount > 0
                    rating: dialog.app.rating ?? 0
                    count: dialog.app.ratingCount ?? 0
                }
                Item { Layout.fillWidth: true }
                QQC2.BusyIndicator {
                    running: dialog.reviewsLoading
                    visible: running
                    Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                    Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                }
                QQC2.Button {
                    visible: dialog.reviews === null && !dialog.reviewsLoading
                    text: i18n("Load reviews")
                    icon.name: "download"
                    onClicked: {
                        dialog.reviewsLoading = true;
                        dialog.installer.loadReviews(dialog.app.key);
                    }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: dialog.reviews === null && !dialog.reviewsLoading
                wrapMode: Text.Wrap
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                text: i18n("Reviews are fetched from odrs.gnome.org when you ask, which tells it which app you are looking at.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: dialog.reviews !== null && dialog.reviews.error !== undefined
                type: Kirigami.MessageType.Warning
                text: dialog.reviews && dialog.reviews.error !== undefined ? i18n("Could not load reviews: %1", dialog.reviews.error) : ""
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: dialog.reviews !== null && dialog.reviews.none === true
                wrapMode: Text.Wrap
                text: i18n("This app has no standard id to look reviews up by.")
            }
            // How the stars split up: one bar per star count.
            Repeater {
                model: dialog.reviews !== null && dialog.reviews.bars !== undefined && dialog.reviews.total > 0 ? [5, 4, 3, 2, 1] : []
                delegate: RowLayout {
                    id: barRow
                    required property int modelData
                    readonly property int n: dialog.reviews.bars[modelData - 1]
                    Layout.fillWidth: true
                    QQC2.Label { text: i18np("%1 star", "%1 stars", modelData); Layout.preferredWidth: Kirigami.Units.gridUnit * 4; opacity: 0.7; font: Kirigami.Theme.smallFont }
                    QQC2.ProgressBar { Layout.fillWidth: true; from: 0; to: dialog.reviews.total; value: barRow.n }
                    QQC2.Label { text: barRow.n; Layout.preferredWidth: Kirigami.Units.gridUnit * 3; horizontalAlignment: Text.AlignRight; opacity: 0.7; font: Kirigami.Theme.smallFont }
                }
            }
            Repeater {
                model: dialog.reviews !== null && dialog.reviews.reviews !== undefined ? dialog.reviews.reviews : []
                delegate: Kirigami.AbstractCard {
                    id: review
                    required property var modelData
                    Layout.fillWidth: true
                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.smallSpacing
                        RowLayout {
                            StarRating { rating: review.modelData.stars; count: 1; showNumbers: false }
                            QQC2.Label { Layout.fillWidth: true; text: review.modelData.summary; font.bold: true; elide: Text.ElideRight; textFormat: Text.PlainText }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: review.modelData.text
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText // somebody else's words: never markup
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            opacity: 0.6
                            font: Kirigami.Theme.smallFont
                            textFormat: Text.PlainText
                            text: [review.modelData.author, review.modelData.version.length > 0 ? i18n("version %1", review.modelData.version) : "", review.modelData.date].filter(t => t.length > 0).join("  ·  ")
                        }
                    }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: dialog.reviews !== null && dialog.reviews.error === undefined && dialog.reviews.none !== true && dialog.reviews.reviews !== undefined && dialog.reviews.reviews.length === 0
                wrapMode: Text.Wrap
                opacity: 0.7
                text: i18n("Nobody has written a review in your language yet.")
            }
        }

        // What exactly gets added, for the source picked above.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.detailKey !== "" && dialog.plans[dialog.detailKey] !== undefined && dialog.plans[dialog.detailKey].ok === true
            spacing: Kirigami.Units.smallSpacing
            readonly property var plan: dialog.plans[dialog.detailKey]
            RowLayout {
                Kirigami.Heading { level: 4; text: i18n("What gets added") ; Layout.fillWidth: true }
                QQC2.Button { text: dialog.showGraph ? i18n("List") : i18n("Graph"); flat: true; onClicked: dialog.showGraph = !dialog.showGraph }
            }
            GraphView {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 15
                visible: dialog.showGraph && !dialog.installer.planGraph.useList
                graphModel: dialog.installer.planGraph
            }
            QQC2.Label {
                visible: dialog.showGraph && !dialog.installer.planGraph.useList
                font: Kirigami.Theme.smallFont
                opacity: 0.7
                text: i18n("Green: new. Blue: upgraded. Grey: already installed and needed.")
            }
            Repeater {
                model: !dialog.showGraph || dialog.installer.planGraph.useList ? ((parent.plan ? parent.plan.items : []).slice(0, 60)) : []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Rectangle { width: Kirigami.Units.smallSpacing; Layout.fillHeight: true; color: modelData.state === "upgrade" ? SourceColors.upgraded : SourceColors.added }
                    QQC2.Label { Layout.fillWidth: true; text: modelData.name + "  " + modelData.version + (modelData.oldVersion ? "  (from " + modelData.oldVersion + ")" : ""); elide: Text.ElideRight }
                    QQC2.Label { text: Qt.locale().formattedDataSize(modelData.download); opacity: 0.7 }
                }
            }
            Kirigami.Heading { level: 5; text: i18n("Equivalent command"); visible: !!(parent.plan && parent.plan.commands.length > 0) }
            QQC2.Label {
                Layout.fillWidth: true
                visible: parent.plan !== undefined && parent.plan.commands.length > 0
                wrapMode: Text.WrapAnywhere
                font.family: "monospace"
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                text: parent.plan ? parent.plan.commands.join("\n") : ""
            }
        }
    }
}

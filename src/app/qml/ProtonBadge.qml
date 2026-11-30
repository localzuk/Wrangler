// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Window
import org.kde.kirigami as Kirigami

// A game's ProtonDB rating as a small badge in ProtonDB's own colours; a click opens the game's page there. A game with
// a Linux build says "Native" instead and nothing is asked. The rating is only asked for once the badge has been on
// screen for a moment, and only while ProtonDB is switched on in Settings.
QQC2.AbstractButton {
    id: badge

    required property QtObject service // ProtonDb
    property string appid: ""          // the game's Steam app id, when known for sure
    property string platform: ""       // "linux", "windows" or ""
    property bool ask: true            // false: show what is known, ask nothing

    readonly property bool isNative: platform === "linux"
    property var info: ({})
    function refresh() { info = appid !== "" ? service.rating(appid) : ({}); }
    onAppidChanged: refresh()
    Component.onCompleted: refresh()
    Connections {
        target: badge.service
        function onRatingReady(id) { if (id === badge.appid) badge.refresh(); }
    }
    // Really on screen: in a shown window, on the page being looked at (a page further down the stack, or one not
    // shown at all, is hidden, and so is everything on it). The badge itself stays hidden until there is an answer,
    // so its row decides.
    readonly property bool shown: parent !== null && parent.visible && Window.window !== null && Window.window.visible
    Timer {
        interval: 400
        running: badge.ask && badge.shown && !badge.isNative && badge.appid !== "" && badge.info.known !== true
                 && badge.service.enabled
        onTriggered: badge.service.want(badge.appid)
    }

    readonly property string tier: isNative ? "native" : (info.reported === true ? info.tier : "none")
    visible: isNative || (appid !== "" && service.enabled && info.known === true)
    enabled: appid !== ""
    hoverEnabled: true
    padding: 0
    text: isNative ? i18n("Native") : info.reported === true ? i18n("ProtonDB: %1", info.label) : i18n("ProtonDB: no reports")
    Accessible.name: isNative ? i18n("Runs natively on Linux")
                            : info.reported === true ? i18n("ProtonDB rating %1, from %2 reports. Opens its ProtonDB page.", info.label, info.total)
                                                     : i18n("ProtonDB has no reports for this game. Opens its ProtonDB page.")
    onClicked: Qt.openUrlExternally(service.pageUrl(appid))
    QQC2.ToolTip.visible: hovered
    QQC2.ToolTip.text: isNative ? i18n("This game has a Linux version, so it does not need Proton.")
        : info.reported === true
            ? (info.trendingTier !== "" && info.trendingTier !== info.tier
                ? i18np("%2 from %1 report, %3 recently. Click to read them on protondb.com.", "%2 from %1 reports, %3 recently. Click to read them on protondb.com.", info.total, info.label, info.trendingLabel)
                : i18np("%2 from %1 report. Click to read it on protondb.com.", "%2 from %1 reports. Click to read them on protondb.com.", info.total, info.label))
            : i18n("Nobody has reported how this game runs with Proton yet. Click to open its page on protondb.com.")

    // ProtonDB's colours, so the tiers read the same as on its site.
    readonly property color fill: ({
        "platinum": "#b4c7dc", "gold": "#cfb53b", "silver": "#a6a6a6", "bronze": "#cd7f32",
        "borked": "#e0453a", "pending": "#7f8c8d", "native": "#27ae60", "none": "#7f8c8d"
    })[tier] ?? "#7f8c8d"
    readonly property bool darkText: tier === "platinum" || tier === "gold" || tier === "silver"

    contentItem: QQC2.Label {
        text: badge.text
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.bold: true
        color: badge.darkText ? "#1b1e20" : "#ffffff"
        leftPadding: Kirigami.Units.smallSpacing * 2
        rightPadding: Kirigami.Units.smallSpacing * 2
        topPadding: 1
        bottomPadding: 1
    }
    background: Rectangle {
        radius: height / 2
        color: badge.fill
        border.width: badge.visualFocus ? 2 : 0
        border.color: Kirigami.Theme.highlightColor
        opacity: badge.hovered ? 0.85 : 1
    }
}

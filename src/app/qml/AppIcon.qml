// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// An app's icon, from whatever the source gave us (a theme name, an image file, or an AppImageHub icon on the web),
// with a sensible stand-in when there is none: a generic application for apps, a plain package for libraries.
Item {
    id: root

    property string iconSource: ""
    property bool isApp: true
    property int size: Kirigami.Units.iconSizes.medium

    // Only AppImageHub's own icon host is ever fetched, and only when a card with one is on screen.
    readonly property bool remote: iconSource.startsWith("https://appimage.github.io/database/")

    implicitWidth: size
    implicitHeight: size
    Layout.preferredWidth: size
    Layout.preferredHeight: size
    // Decorative: the name next to it already says what it is.
    Accessible.ignored: true

    Kirigami.Icon {
        anchors.fill: parent
        // While a web icon loads, or if it cannot, the stand-in shows.
        visible: !root.remote || web.status !== Image.Ready
        readonly property string standIn: root.isApp ? "application-x-executable" : "package-x-generic"
        source: root.remote ? "" : (root.iconSource !== "" ? root.iconSource : standIn)
        fallback: standIn
        opacity: root.iconSource === "" && !root.isApp ? 0.5 : 1
    }
    Image {
        id: web
        anchors.fill: parent
        visible: status === Image.Ready
        source: root.remote ? root.iconSource : ""
        asynchronous: true
        cache: true
        fillMode: Image.PreserveAspectFit
        sourceSize: Qt.size(root.size * 2, root.size * 2)
    }
}

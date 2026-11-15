// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import net.tonyayre.wrangler

Kirigami.Page {
    id: page

    required property QtObject inventory

    signal openItem(string refKey)
    // Zooming in is a step in the page stack (the page is pushed again, already zoomed), so the one Back arrow in the
    // title bar, Alt+Left and the mouse's back button all walk back: app, then category, then the whole map.
    signal zoomInto(var names)
    signal zoomOut()

    readonly property int currentMode: map.mode
    property var startFocus: []
    property int startMode: 0

    title: i18n("Map")
    padding: 0

    property bool appsOnly: true
    function refresh() { map.tree = inventory.mapTree(appsOnly); }
    onAppsOnlyChanged: refresh()
    Component.onCompleted: { map.mode = startMode; refresh(); map.focusNames = startFocus; }
    Connections {
        target: page.inventory
        function onCountChanged() { page.refresh(); }
        function onOverridesChanged() { page.refresh(); }
    }

    header: RowLayout {
        Layout.margins: Kirigami.Units.smallSpacing
        spacing: Kirigami.Units.largeSpacing

        QQC2.ComboBox {
            Accessible.name: i18n("Kind of map")
            model: [i18n("Treemap"), i18n("Sunburst")]
            currentIndex: map.mode
            onActivated: index => { map.mode = index; page.startMode = index; }
        }
        QQC2.ComboBox {
            Accessible.name: i18n("Which items to include")
            model: [i18n("Apps"), i18n("Everything")]
            currentIndex: page.appsOnly ? 0 : 1
            onActivated: index => page.appsOnly = index === 0
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: map.hoverText.length > 0 ? map.hoverText : map.focusPath
            elide: Text.ElideRight
        }
    }

    MapView {
        id: map
        Accessible.role: Accessible.Graphic
        Accessible.name: i18n("Map of everything installed, by source and category")
        Accessible.description: i18n("A picture only: the Installed page lists the same items with their sizes")
        anchors.fill: parent
        textColor: Kirigami.Theme.textColor
        backgroundColor: Kirigami.Theme.backgroundColor
        onItemActivated: key => page.openItem(key)
        onZoomRequested: names => page.zoomInto(names)
        onZoomOutRequested: page.zoomOut()
    }
}

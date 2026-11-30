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
    property bool balanced: true
    signal balancedChosen(bool value) // the choice is kept by the window, for every map page
    // Sources (as numbers in strings) and category names left off the map, so the big ones do not crowd out the rest.
    property var hiddenSources: []
    property var hiddenCategories: []
    readonly property int hiddenCount: hiddenSources.length + hiddenCategories.length
    signal hiddenChanged(var sources, var categories)
    property var filters: []
    function refresh() {
        map.tree = inventory.mapTree(appsOnly, hiddenSources, hiddenCategories);
        filters = inventory.mapFilters(appsOnly);
    }
    function setHidden(kind, id, hide) {
        const list = (kind === "source" ? hiddenSources : hiddenCategories).filter(x => x !== id);
        if (hide) list.push(id);
        if (kind === "source") hiddenSources = list; else hiddenCategories = list;
        hiddenChanged(hiddenSources, hiddenCategories);
    }
    function isHidden(kind, id) { return (kind === "source" ? hiddenSources : hiddenCategories).indexOf(id) >= 0; }
    onAppsOnlyChanged: refresh()
    onHiddenSourcesChanged: refresh()
    onHiddenCategoriesChanged: refresh()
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
        QQC2.ComboBox {
            Accessible.name: i18n("How blocks are sized")
            model: [i18n("Balanced sizes"), i18n("Exact scale")]
            currentIndex: page.balanced ? 0 : 1
            onActivated: index => page.balancedChosen(index === 0)
            QQC2.ToolTip.text: i18n("Balanced keeps bigger things bigger but stops one block, such as games, filling the map. Every block's real size is the same either way.")
            QQC2.ToolTip.visible: hovered
        }
        QQC2.Button {
            icon.name: "view-visible"
            text: page.hiddenCount > 0 ? i18n("Hide… (%1 hidden)", page.hiddenCount) : i18n("Hide…")
            highlighted: page.hiddenCount > 0
            onClicked: hideMenu.popup()
            QQC2.ToolTip.text: i18n("Leave a source or category off the map, so a big one does not crowd out the rest")
            QQC2.ToolTip.visible: hovered
            QQC2.Menu {
                id: hideMenu
                QQC2.MenuItem {
                    text: i18n("Show everything again")
                    enabled: page.hiddenCount > 0
                    icon.name: "edit-clear"
                    onTriggered: { page.hiddenSources = []; page.hiddenCategories = []; page.hiddenChanged([], []); }
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem { text: i18n("Sources"); enabled: false; font.bold: true }
                Repeater {
                    model: page.filters.filter(f => f.kind === "source")
                    delegate: QQC2.MenuItem {
                        required property var modelData
                        checkable: true
                        checked: page.isHidden("source", modelData.id)
                        text: i18n("%1 · %2", modelData.name, Qt.locale().formattedDataSize(modelData.size))
                        onToggled: page.setHidden("source", modelData.id, checked)
                    }
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem { text: i18n("Categories"); enabled: false; font.bold: true }
                Repeater {
                    model: page.filters.filter(f => f.kind === "category")
                    delegate: QQC2.MenuItem {
                        required property var modelData
                        checkable: true
                        checked: page.isHidden("category", modelData.id)
                        text: i18n("%1 · %2", modelData.name, Qt.locale().formattedDataSize(modelData.size))
                        onToggled: page.setHidden("category", modelData.id, checked)
                    }
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: map.hoverText.length > 0 ? map.hoverText : map.focusPath
            elide: Text.ElideRight
        }
    }

    MapView {
        id: map
        balanced: page.balanced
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

    // Before the first inventory has arrived there is nothing to draw: say what is happening.
    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.gridUnit * 4
        visible: page.inventory.loading && page.inventory.count === 0
        icon.name: "view-refresh"
        text: i18n("Reading what is installed…")
        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            running: parent.visible
            Accessible.name: i18n("Loading")
        }
    }
}

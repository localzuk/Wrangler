// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import net.tonyayre.wrangler

// Pan with the scrollbars or by dragging, zoom with Ctrl+wheel or the buttons.
Item {
    id: view

    // DependencyGraphModel or PlanGraphModel: both expose nodes, edges, contentWidth/Height and busy.
    required property QtObject graphModel

    signal recentre(string key)
    signal openItem(string key)

    property real zoom: 1.0

    // Opaque, so nothing from a page behind a dialog shows through the graph.
    Rectangle { anchors.fill: parent; color: Kirigami.Theme.backgroundColor; z: -1 }

    // Until the user zooms by hand the graph stays fitted: the view is often laid out (or hidden in another tab) at
    // a different size from the one it ends up with, so it is refitted whenever its size or visibility settles.
    property bool userZoomed: false
    function fit() {
        if (width <= 0 || height <= 0) {
            return; // not laid out yet: the size change below fits it
        }
        const w = graphModel.contentWidth + 40, h = graphModel.contentHeight + 40;
        if (w > 0 && h > 0) {
            zoom = Math.min(1.0, Math.max(0.2, Math.min(width / w, height / h)));
        }
    }
    Connections {
        target: view.graphModel
        function onLayoutChanged() { view.userZoomed = false; Qt.callLater(view.fit); }
    }
    onWidthChanged: if (!userZoomed) Qt.callLater(fit)
    onHeightChanged: if (!userZoomed) Qt.callLater(fit)
    onVisibleChanged: if (visible && !userZoomed) Qt.callLater(fit)
    Component.onCompleted: Qt.callLater(fit)

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: Math.max(width, (graphModel.contentWidth + 40) * view.zoom)
        contentHeight: Math.max(height, (graphModel.contentHeight + 40) * view.zoom)
        boundsBehavior: Flickable.StopAtBounds
        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
        QQC2.ScrollBar.horizontal: QQC2.ScrollBar {}

        WheelHandler {
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => {
                view.userZoomed = true;
                view.zoom = Math.max(0.2, Math.min(2.0, view.zoom * (event.angleDelta.y > 0 ? 1.1 : 1 / 1.1)));
            }
        }

        Item {
            id: canvas
            x: 20 * view.zoom
            y: 20 * view.zoom
            width: graphModel.contentWidth
            height: graphModel.contentHeight
            scale: view.zoom
            transformOrigin: Item.TopLeft

            GraphEdgesItem {
                anchors.fill: parent
                edges: view.graphModel.edges
                color: Qt.alpha(Kirigami.Theme.textColor, 0.55)
                optionalColor: Qt.alpha(Kirigami.Theme.textColor, 0.35)
            }

            Repeater {
                model: view.graphModel.nodes
                delegate: Rectangle {
                    id: node
                    required property var modelData

                    readonly property color base: modelData.added ? SourceColors.added : modelData.upgraded ? SourceColors.upgraded : modelData.remove ? SourceColors.removed : (modelData.source >= 0 ? SourceColors.source(modelData.source) : Kirigami.Theme.disabledTextColor)

                    // A node is a button: focusable, named, and operable from the keyboard (Enter centres, Shift+Enter opens).
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.more ? i18n("Show %1", modelData.label) : (modelData.label + (modelData.sub ? " " + modelData.sub : "") + (modelData.remove ? i18n(", will be removed") : modelData.added ? i18n(", new") : modelData.upgraded ? i18n(", upgraded") : ""))
                    Accessible.description: modelData.more ? "" : i18n("Press Enter to centre the graph on this item, Shift+Enter to open it")
                    activeFocusOnTab: true
                    function activate(open) {
                        if (modelData.more) view.graphModel.expand(modelData.moreKey);
                        else if (open) view.openItem(modelData.key);
                        else view.recentre(modelData.key);
                    }
                    Keys.onReturnPressed: event => { node.activate(event.modifiers & Qt.ShiftModifier); event.accepted = true; }
                    Keys.onEnterPressed: event => { node.activate(event.modifiers & Qt.ShiftModifier); event.accepted = true; }
                    Keys.onSpacePressed: event => { node.activate(false); event.accepted = true; }
                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    height: modelData.h
                    radius: Kirigami.Units.smallSpacing
                    color: (modelData.remove || modelData.added || modelData.upgraded) ? Qt.alpha(base, 0.35) : (modelData.center ? Qt.alpha(base, 0.45) : Qt.alpha(base, modelData.more ? 0.05 : 0.18))
                    border.width: node.activeFocus ? 4 : (modelData.center ? 3 : 1.5)
                    border.color: base

                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 12
                        QQC2.Label {
                            width: parent.width
                            text: node.modelData.label
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            font.bold: node.modelData.center || node.modelData.more
                            font.strikeout: node.modelData.remove === true
                        }
                        QQC2.Label {
                            width: parent.width
                            visible: !node.modelData.more
                            text: (node.modelData.sub ?? "") + (node.modelData.explicit ? "  ★" : "") + (node.modelData.orphan ? "  ⚠" : "")
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            opacity: 0.7
                            font: Kirigami.Theme.smallFont
                        }
                    }

                    HoverHandler { id: hover }
                    QQC2.ToolTip.visible: hover.hovered && !node.modelData.more
                    QQC2.ToolTip.text: node.modelData.more ? "" : i18n("%1 · %2\nClick to centre, double-click to open", node.modelData.label,
                                                                       Qt.locale().formattedDataSize(node.modelData.size ?? 0))
                    TapHandler {
                        onTapped: node.modelData.more ? view.graphModel.expand(node.modelData.moreKey) : view.recentre(node.modelData.key)
                    }
                    TapHandler {
                        acceptedButtons: Qt.LeftButton
                        gesturePolicy: TapHandler.DragThreshold
                        onDoubleTapped: if (!node.modelData.more) view.openItem(node.modelData.key)
                    }
                }
            }
        }
    }

    RowLayout {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        QQC2.Button { icon.name: "zoom-out"; Accessible.name: i18n("Zoom out"); onClicked: { view.userZoomed = true; view.zoom = Math.max(0.2, view.zoom / 1.2); } }
        QQC2.Button { icon.name: "zoom-fit-best"; Accessible.name: i18n("Fit the graph to the window"); onClicked: { view.userZoomed = false; view.fit(); } }
        QQC2.Button { icon.name: "zoom-in"; Accessible.name: i18n("Zoom in"); onClicked: { view.userZoomed = true; view.zoom = Math.min(2.0, view.zoom * 1.2); } }
    }

    QQC2.BusyIndicator {
        anchors.centerIn: parent
        running: view.graphModel.busy
        visible: running
    }
}

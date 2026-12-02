// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// What an app page shows beyond its summary, like Discover: screenshots (click one to enlarge it), the long
// description, links, and for an installed Flatpak what its sandbox lets it do. Everything arrives from a worker
// thread; images load in the background and are kept on disk.
ColumnLayout {
    id: view

    required property QtObject service // AppDetailsService
    required property string requestKey
    property string appstreamId: ""
    property bool preferFlatpak: false
    property string flatpakItemId: "" // an installed Flatpak app: also show its permissions
    property string snapName: ""      // the app as a snap: the Snap store's page when the catalogue has nothing
    property bool showPermissions: flatpakItemId !== ""

    property var details: ({})
    property bool loading: false
    readonly property var screenshots: details.screenshots ?? []
    readonly property var links: details.links ?? []
    readonly property var permissions: details.permissions ?? []

    function load() {
        if (appstreamId === "" && flatpakItemId === "" && snapName === "") {
            details = ({});
            return;
        }
        loading = true;
        service.request(requestKey, appstreamId, preferFlatpak, flatpakItemId, snapName);
    }
    onAppstreamIdChanged: Qt.callLater(load)
    onFlatpakItemIdChanged: Qt.callLater(load)
    onSnapNameChanged: Qt.callLater(load)
    Component.onCompleted: load()
    Connections {
        target: view.service
        function onDetailsReady(key, data) {
            if (key !== view.requestKey) return;
            view.details = data;
            view.loading = false;
        }
    }

    spacing: Kirigami.Units.largeSpacing

    RowLayout {
        visible: view.loading
        QQC2.BusyIndicator { running: view.loading; Accessible.name: i18n("Loading the app's details") }
        QQC2.Label { text: i18n("Loading the app's details…"); opacity: 0.7 }
    }

    // ---- Screenshots
    Kirigami.Heading {
        level: 2
        text: i18n("Screenshots")
        visible: view.screenshots.length > 0
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: view.screenshots.length > 0 && !view.service.screenshotsAllowed
        wrapMode: Text.Wrap
        opacity: 0.7
        text: i18np("This app has %1 screenshot. Showing screenshots is switched off in Settings, so none are downloaded.",
                    "This app has %1 screenshots. Showing screenshots is switched off in Settings, so none are downloaded.",
                    view.screenshots.length)
    }
    ListView {
        id: gallery
        Layout.fillWidth: true
        Layout.preferredHeight: Kirigami.Units.gridUnit * 11
        visible: view.screenshots.length > 0 && view.service.screenshotsAllowed
        orientation: ListView.Horizontal
        spacing: Kirigami.Units.largeSpacing
        clip: true
        model: visible ? view.screenshots : []
        Accessible.name: i18n("Screenshots")
        QQC2.ScrollBar.horizontal: QQC2.ScrollBar {}
        delegate: QQC2.AbstractButton {
            id: shot
            required property var modelData
            required property int index
            height: gallery.height - Kirigami.Units.largeSpacing
            width: thumb.status === Image.Ready && thumb.implicitHeight > 0
                   ? Math.min(Kirigami.Units.gridUnit * 30, height * thumb.implicitWidth / thumb.implicitHeight)
                   : height * 16 / 10
            Accessible.name: modelData.caption !== ""
                ? i18n("Screenshot %1 of %2: %3. Opens it larger.", index + 1, view.screenshots.length, modelData.caption)
                : i18n("Screenshot %1 of %2. Opens it larger.", index + 1, view.screenshots.length)
            onClicked: viewer.show(index)
            hoverEnabled: true
            QQC2.ToolTip.text: modelData.caption
            QQC2.ToolTip.visible: hovered && modelData.caption !== ""
            contentItem: Item {
                Rectangle {
                    anchors.fill: parent
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.alternateBackgroundColor
                    border.color: shot.hovered || shot.visualFocus ? Kirigami.Theme.highlightColor : Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.15)
                    border.width: 1
                }
                Image {
                    id: thumb
                    anchors.fill: parent
                    anchors.margins: 1
                    source: shot.modelData.thumbnail
                    asynchronous: true
                    cache: true
                    fillMode: Image.PreserveAspectFit
                    sourceSize.height: shot.height * 2
                }
                QQC2.BusyIndicator {
                    anchors.centerIn: parent
                    running: thumb.status === Image.Loading
                    visible: running
                    Accessible.name: i18n("Loading the screenshot")
                }
                Kirigami.Icon {
                    anchors.centerIn: parent
                    width: Kirigami.Units.iconSizes.large
                    height: width
                    visible: thumb.status === Image.Error
                    source: "image-x-generic"
                    opacity: 0.5
                }
            }
        }
    }

    // ---- Description
    Kirigami.Heading {
        level: 2
        text: i18n("About")
        visible: description.text !== ""
    }
    QQC2.Label {
        id: description
        Layout.fillWidth: true
        visible: text !== ""
        wrapMode: Text.Wrap
        // Rich text built from AppStream's own small markup (paragraphs and lists); everything else was escaped.
        textFormat: Text.RichText
        text: view.details.description ?? ""
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: (view.details.developer ?? "") !== ""
        opacity: 0.7
        text: i18n("By %1", view.details.developer ?? "")
    }

    // ---- Links
    Flow {
        Layout.fillWidth: true
        visible: view.links.length > 0
        spacing: Kirigami.Units.smallSpacing
        Repeater {
            model: view.links
            delegate: QQC2.Button {
                required property var modelData
                flat: true
                icon.name: modelData.icon
                text: modelData.label
                onClicked: Qt.openUrlExternally(modelData.url)
                hoverEnabled: true
                QQC2.ToolTip.text: modelData.url
                QQC2.ToolTip.visible: hovered
            }
        }
    }

    // ---- Permissions (installed Flatpaks)
    Kirigami.Heading {
        level: 2
        text: i18n("Permissions")
        visible: view.showPermissions && view.details.permissionsKnown !== undefined
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: view.showPermissions && view.details.permissionsKnown === false
        wrapMode: Text.Wrap
        opacity: 0.7
        text: i18n("Flatpak could not say what this app may do.")
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: view.showPermissions && view.details.permissionsKnown === true && view.permissions.length === 0
        wrapMode: Text.Wrap
        text: i18n("No special permissions: it only sees its own files, and asks through the system when it needs more.")
    }
    PermissionList {
        Layout.fillWidth: true
        visible: view.showPermissions && view.permissions.length > 0
        entries: view.permissions
    }

    // ---- The enlarged screenshot, with the others a click or an arrow key away.
    QQC2.Popup {
        id: viewer
        property int current: 0
        function show(i) { current = i; open(); contentItem.forceActiveFocus(); }
        parent: QQC2.Overlay.overlay
        anchors.centerIn: parent
        width: parent ? parent.width * 0.9 : 0
        height: parent ? parent.height * 0.9 : 0
        modal: true
        focus: true
        padding: Kirigami.Units.largeSpacing
        readonly property var shot: view.screenshots[current] ?? ({})
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            focus: true
            Accessible.name: i18n("Screenshot %1 of %2", viewer.current + 1, view.screenshots.length)
            Keys.onLeftPressed: viewer.current = Math.max(0, viewer.current - 1)
            Keys.onRightPressed: viewer.current = Math.min(view.screenshots.length - 1, viewer.current + 1)
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Image {
                    id: large
                    anchors.fill: parent
                    source: viewer.opened ? (viewer.shot.image ?? "") : ""
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                }
                // The small one stands in while the large one arrives.
                Image {
                    anchors.fill: parent
                    visible: large.status !== Image.Ready
                    source: viewer.opened ? (viewer.shot.thumbnail ?? "") : ""
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    opacity: 0.6
                }
                QQC2.BusyIndicator {
                    anchors.centerIn: parent
                    running: large.status === Image.Loading
                    visible: running
                    Accessible.name: i18n("Loading the screenshot")
                }
            }
            RowLayout {
                Layout.fillWidth: true
                QQC2.ToolButton {
                    icon.name: "go-previous"
                    text: i18n("Previous")
                    display: QQC2.AbstractButton.IconOnly
                    enabled: viewer.current > 0
                    onClicked: viewer.current -= 1
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: (viewer.shot.caption ?? "") !== ""
                        ? i18n("%1 of %2: %3", viewer.current + 1, view.screenshots.length, viewer.shot.caption)
                        : i18n("%1 of %2", viewer.current + 1, view.screenshots.length)
                }
                QQC2.ToolButton {
                    icon.name: "go-next"
                    text: i18n("Next")
                    display: QQC2.AbstractButton.IconOnly
                    enabled: viewer.current < view.screenshots.length - 1
                    onClicked: viewer.current += 1
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                }
                QQC2.ToolButton {
                    icon.name: "window-close"
                    text: i18n("Close")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: viewer.close()
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                }
            }
        }
    }
}

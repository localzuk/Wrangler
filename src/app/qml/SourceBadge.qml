// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Coloured source badge; Source enum order: Native, Aur, Flatpak, Snap, AppImage.
Rectangle {
    id: root

    required property int source
    required property string text

    implicitWidth: label.implicitWidth + Kirigami.Units.largeSpacing * 2
    implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing
    radius: height / 2
    color: SourceColors.source(source)

    QQC2.Label {
        id: label
        anchors.centerIn: parent
        text: root.text
        color: "white"
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.bold: true
    }
}

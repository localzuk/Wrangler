// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Five stars, filled to the nearest whole star, with the average and how many people rated.
Row {
    id: root

    property real rating: 0
    property int count: 0
    property bool showNumbers: true

    readonly property int filled: Math.max(0, Math.min(5, Math.round(rating)))

    spacing: Kirigami.Units.smallSpacing
    visible: count > 0
    Accessible.role: Accessible.StaticText
    Accessible.name: i18np("Rated %2 out of 5 by %1 person", "Rated %2 out of 5 by %1 people", count, rating.toFixed(1))

    QQC2.Label {
        text: "★".repeat(root.filled) + "☆".repeat(5 - root.filled)
        color: Kirigami.Theme.neutralTextColor
        Accessible.ignored: true
    }
    QQC2.Label {
        visible: root.showNumbers
        text: root.rating.toFixed(1) + " (" + root.count + ")"
        opacity: 0.7
        font: Kirigami.Theme.smallFont
        anchors.verticalCenter: parent.verticalCenter
        Accessible.ignored: true
    }
}

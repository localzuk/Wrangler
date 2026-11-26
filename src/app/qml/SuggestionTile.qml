// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// One suggested app on the Overview: icon, name, a line about it and how people rate it.
Kirigami.AbstractCard {
    id: root

    required property var app
    property bool ratings: true

    showClickFeedback: true
    Accessible.name: i18n("%1: %2", app.name, app.summary)

    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing
        AppIcon {
            iconSource: root.app.icon ?? ""
            size: Kirigami.Units.iconSizes.large
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            QQC2.Label {
                Layout.fillWidth: true
                text: root.app.name
                textFormat: Text.PlainText
                font.bold: true
                elide: Text.ElideRight
            }
            QQC2.Label {
                Layout.fillWidth: true
                text: root.app.summary
                textFormat: Text.PlainText
                opacity: 0.7
                font: Kirigami.Theme.smallFont
                elide: Text.ElideRight
            }
            RowLayout {
                StarRating {
                    visible: root.ratings && root.app.ratingCount > 0
                    rating: root.app.rating
                    count: root.app.ratingCount
                }
                QQC2.Label {
                    visible: root.app.installed
                    text: i18n("Installed ✓")
                    opacity: 0.7
                    font: Kirigami.Theme.smallFont
                }
            }
        }
    }
}

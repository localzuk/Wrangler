// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject inventory
    required property string refKey
    required property QtObject removal
    required property QtObject history

    property int initialTab: 0
    property bool autoRemove: false
    signal openItem(string refKey)

    readonly property var d: inventory.details(refKey)
    title: d.name ?? i18n("Details")
    padding: 0

    header: QQC2.TabBar {
        id: tabs
        currentIndex: page.initialTab
        QQC2.TabButton { text: i18n("Info") }
        QQC2.TabButton { text: i18n("Dependencies") }
        QQC2.TabButton { text: i18n("Why installed?") }
        QQC2.TabButton { text: i18n("History") }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        DetailInfoTab {
            autoRemove: page.autoRemove
            removal: page.removal
            inventory: page.inventory
            refKey: page.refKey
            onOpenItem: key => page.openItem(key)
        }
        DependenciesTab {
            inventory: page.inventory
            refKey: page.refKey
            onOpenItem: key => page.openItem(key)
        }
        WhyTab {
            inventory: page.inventory
            refKey: page.refKey
            onOpenItem: key => page.openItem(key)
        }
        HistoryTab {
            inventory: page.inventory
            history: page.history
            refKey: page.refKey
        }
    }
}

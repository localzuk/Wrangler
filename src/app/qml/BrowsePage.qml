// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page

    required property QtObject installer
    required property QtObject inventory
    required property QtObject removal
    readonly property QtObject prefs: installer.preferences
    readonly property bool tiles: prefs.browseTiles // apps as tiles rather than a list

    title: i18n("Browse")
    padding: 0

    signal openSettings()

    property var mergeSource: null
    // Used by --page choose:<text> to open the first result's chooser once it arrives.
    function chooseFirst() {
        if (installer.results.length > 0) chooser.openFor(installer.results[0]);
    }
    function searchFor(text) { field.text = text; installer.search(text); }

    // Exploring by category: pick one on the landing page, and the search box then narrows within it.
    property string activeCategory: ""
    property string activeCategoryName: ""
    property var categoryList: []
    function refreshCategories() { categoryList = installer.categories(); }
    function openCategory(key, name) {
        activeCategory = key;
        activeCategoryName = name;
        field.text = "";
        installer.browseCategory(key, "");
    }
    // A search across everything (no category chosen): the way back to the category list is the same as out of a category.
    readonly property bool searchingAll: activeCategory === "" && (installer.query.length >= 2 || field.text.trim().length > 0)
    readonly property bool canGoBack: activeCategory !== "" || searchingAll
    // Nothing typed and no category chosen: the categories to explore are shown instead of results.
    readonly property bool landing: activeCategory === "" && installer.query.length < 2
    function leaveCategory() {
        activeCategory = "";
        activeCategoryName = "";
        field.text = "";
        installer.clearFilter(); // a filter belongs to the browsing it was set in
        installer.search("");
    }
    function runQuery() {
        const text = field.text.trim();
        if (activeCategory !== "") installer.browseCategory(activeCategory, text.length >= 2 ? text : "");
        else installer.search(text);
    }
    Component.onCompleted: refreshCategories()
    Connections {
        target: page.installer
        function onIndexChanged() { page.refreshCategories(); }
    }
    // While inside a category, back (the button, Alt+Left, the mouse's back button) returns to the category list.
    onBackRequested: event => {
        if (page.canGoBack) {
            page.leaveCategory();
            event.accepted = true;
        }
    }
    Shortcut {
        sequences: [StandardKey.Cancel]
        enabled: page.canGoBack && page.isCurrentPage
        onActivated: page.leaveCategory()
    }
    SourceChooserDialog {
        id: chooser
        installer: page.installer
        removal: page.removal
    }

    Timer {
        id: debounce
        interval: 350 // wait for the typing to settle before asking the network
        onTriggered: page.runQuery()
    }

    header: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.margins: Kirigami.Units.smallSpacing
            Kirigami.SearchField {
                id: field
                Layout.fillWidth: true
                placeholderText: page.activeCategory !== ""
                    ? i18n("Filter %1", page.activeCategoryName)
                    : i18n("Search apps and packages across pacman, Flatpak, Snap and AppImage")
                onTextChanged: debounce.restart()
                Component.onCompleted: forceActiveFocus()
            }
            QQC2.ToolButton {
                icon.name: "configure"
                text: i18n("Settings")
                display: QQC2.AbstractButton.IconOnly
                onClicked: page.openSettings()
                QQC2.ToolTip.text: i18n("Source preferences and privacy")
                QQC2.ToolTip.visible: hovered
            }
        }
        RowLayout {
            Layout.leftMargin: Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            visible: page.canGoBack
            QQC2.ToolButton {
                icon.name: "go-previous"
                text: i18n("All categories")
                display: QQC2.AbstractButton.TextBesideIcon
                onClicked: page.leaveCategory()
            }
            Kirigami.Heading { level: 3; text: page.activeCategory !== "" ? page.activeCategoryName : i18n("Search results") }
            Item { Layout.fillWidth: true; visible: page.activeCategory === "" }
            QQC2.Label {
                visible: page.activeCategory !== ""
                Layout.fillWidth: true
                opacity: 0.7
                readonly property int total: {
                    const c = page.categoryList.find(x => x.key === page.activeCategory);
                    return c ? c.count : 0;
                }
                // The list is paged (A to Z): say which part is on screen, so nothing is silently out of reach.
                readonly property int from: page.installer.page * page.installer.pageSize + 1
                readonly property int to: page.installer.page * page.installer.pageSize + page.installer.results.length
                text: page.installer.categoryTotal > page.installer.results.length
                    ? (page.activeCategory === "other"
                        ? i18n("Packages %1 to %2 of %3", from, to, page.installer.categoryTotal)
                        : i18n("Apps %1 to %2 of %3", from, to, page.installer.categoryTotal))
                    : (page.activeCategory === "other" ? i18np("%1 package", "%1 packages", page.installer.results.length)
                                                       : i18np("%1 app", "%1 apps", page.installer.results.length))
            }
        }
        // Narrow and order the list: by where the app comes from, its licence, how well people rate it.
        Flow {
            id: filters
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            visible: page.canGoBack
            spacing: Kirigami.Units.smallSpacing

            readonly property var sourceChoices: [
                { bit: 0, name: i18n("pacman") }, { bit: 1, name: i18n("AUR") }, { bit: 2, name: i18n("Flatpak") },
                { bit: 3, name: i18n("Snap") }, { bit: 4, name: i18n("AppImage") }, { bit: 5, name: i18n("Steam") }
            ]
            function toggleSource(bit) {
                page.installer.setFilter(page.installer.filterSources ^ (1 << bit), page.installer.filterLicense,
                                         page.installer.filterMinRating, page.installer.filterSort);
            }
            function apply(license, minRating, sort) {
                page.installer.setFilter(page.installer.filterSources, license, minRating, sort);
            }

            // Straight into the wrapping row: six sources side by side do not fit a narrow window.
            QQC2.Label { text: i18n("From"); opacity: 0.7; height: licenseBox.height; verticalAlignment: Text.AlignVCenter }
            Repeater {
                model: filters.sourceChoices
                delegate: QQC2.Button {
                    required property var modelData
                    flat: !checked
                    checkable: true
                    text: modelData.name
                    checked: (page.installer.filterSources & (1 << modelData.bit)) !== 0
                    onClicked: filters.toggleSource(modelData.bit)
                    Accessible.name: i18n("Only show apps from %1", modelData.name)
                }
            }
            QQC2.ComboBox {
                id: licenseBox
                Accessible.name: i18n("Licence")
                readonly property var families: [{ key: "", name: i18n("Any licence") }].concat(page.installer.licenseFamilies())
                model: families
                textRole: "name"
                currentIndex: Math.max(0, families.findIndex(f => f.key === page.installer.filterLicense))
                onActivated: index => filters.apply(families[index].key, page.installer.filterMinRating, page.installer.filterSort)
            }
            QQC2.ComboBox {
                id: ratingBox
                visible: page.installer.ratingsEnabled
                Accessible.name: i18n("Minimum rating")
                readonly property var steps: [
                    { value: 0, name: i18n("Any rating") }, { value: 3, name: i18n("3 stars and up") },
                    { value: 4, name: i18n("4 stars and up") }, { value: 4.5, name: i18n("4.5 stars and up") }
                ]
                model: steps
                textRole: "name"
                currentIndex: Math.max(0, steps.findIndex(s => s.value === page.installer.filterMinRating))
                onActivated: index => filters.apply(page.installer.filterLicense, steps[index].value, page.installer.filterSort)
            }
            QQC2.ComboBox {
                id: sortBox
                Accessible.name: i18n("Order by")
                readonly property var orders: {
                    const list = [
                        { value: 0, name: page.activeCategory !== "" ? i18n("Order: A to Z") : i18n("Order: best match") },
                        { value: 1, name: i18n("Order: name") },
                        { value: 7, name: i18n("Order: name, Z to A") },
                        { value: 4, name: i18n("Order: source") },
                        { value: 5, name: i18n("Order: largest first") },
                        { value: 6, name: i18n("Order: smallest first") }
                    ];
                    if (page.installer.ratingsEnabled) {
                        list.push({ value: 2, name: i18n("Order: rating") });
                        list.push({ value: 3, name: i18n("Order: most reviewed") });
                    }
                    return list;
                }
                model: orders
                textRole: "name"
                currentIndex: Math.max(0, orders.findIndex(o => o.value === page.installer.filterSort))
                onActivated: index => filters.apply(page.installer.filterLicense, page.installer.filterMinRating, orders[index].value)
            }
            Row {
                spacing: 0
                QQC2.ToolButton {
                    icon.name: "view-list-details"
                    checkable: true
                    checked: !page.tiles
                    onClicked: { page.prefs.browseTiles = false; checked = Qt.binding(() => !page.tiles); }
                    Accessible.name: i18n("Show as a list")
                    QQC2.ToolTip.text: Accessible.name
                    QQC2.ToolTip.visible: hovered
                }
                QQC2.ToolButton {
                    icon.name: "view-list-icons"
                    checkable: true
                    checked: page.tiles
                    onClicked: { page.prefs.browseTiles = true; checked = Qt.binding(() => page.tiles); }
                    Accessible.name: i18n("Show as tiles")
                    QQC2.ToolTip.text: Accessible.name
                    QQC2.ToolTip.visible: hovered
                }
            }
            QQC2.ToolButton {
                visible: page.installer.filterActive
                icon.name: "edit-clear-all"
                text: i18n("Clear filters")
                onClicked: page.installer.clearFilter()
            }
        }
        QQC2.Label {
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            opacity: 0.7
            font: Kirigami.Theme.smallFont
            text: page.installer.indexInfo
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.installer.dryRun
            type: Kirigami.MessageType.Information
            text: i18n("Dry-run mode: installs are only recorded, nothing on this system is changed.")
        }
        Kirigami.Separator { Layout.fillWidth: true }
    }

    // Page controls under the list: the people who scroll to the end of a long category find the way on right there.
    footer: ColumnLayout {
        spacing: 0
        visible: page.activeCategory !== "" && page.installer.categoryTotal > 0
        Kirigami.Separator { Layout.fillWidth: true }
        RowLayout {
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label { text: i18n("Per page"); opacity: 0.7 }
            QQC2.ComboBox {
                id: sizeBox
                Accessible.name: i18n("Apps per page")
                model: [50, 100, 250]
                currentIndex: Math.max(0, model.indexOf(page.installer.pageSize))
                onActivated: index => page.installer.setPageSize(model[index])
            }
            Item { Layout.fillWidth: true }
            QQC2.ToolButton {
                icon.name: "go-first"
                Accessible.name: i18n("First page")
                enabled: page.installer.page > 0
                onClicked: page.installer.goToPage(0)
            }
            QQC2.ToolButton {
                icon.name: "go-previous"
                Accessible.name: i18n("Previous page")
                enabled: page.installer.page > 0
                onClicked: page.installer.goToPage(page.installer.page - 1)
            }
            QQC2.Label {
                text: i18n("Page %1 of %2", page.installer.page + 1, Math.max(1, page.installer.pageCount))
                Layout.minimumWidth: Kirigami.Units.gridUnit * 6
                horizontalAlignment: Text.AlignHCenter
            }
            QQC2.ToolButton {
                icon.name: "go-next"
                Accessible.name: i18n("Next page")
                enabled: page.installer.page + 1 < page.installer.pageCount
                onClicked: page.installer.goToPage(page.installer.page + 1)
            }
            QQC2.ToolButton {
                icon.name: "go-last"
                Accessible.name: i18n("Last page")
                enabled: page.installer.page + 1 < page.installer.pageCount
                onClicked: page.installer.goToPage(page.installer.pageCount - 1)
            }
        }
    }

    // The way a card looks, in a list or as a tile.
    component AppCard: Kirigami.AbstractCard {
        id: card
        required property var modelData
        required property Item rowItem // the row of the list this card sits in, to tell whether it is on screen
        readonly property string sizeText: modelData.size > 0 ? Qt.locale().formattedDataSize(modelData.size) : ""
        showClickFeedback: true
        onClicked: chooser.openFor(Object.assign({}, modelData, { summary: card.summary }))

        // A game without a description asks for one once it has stayed on screen for a moment.
        property string fetched: ""
        readonly property string summary: fetched !== "" ? fetched : modelData.summary
        readonly property bool onScreen: rowItem.height > 0 && rowItem.y + rowItem.height > resultsList.contentY
                                         && rowItem.y < resultsList.contentY + resultsList.height
        Timer {
            interval: 500
            running: card.onScreen && (card.modelData.steamId ?? "") !== "" && card.fetched === ""
            onTriggered: page.installer.wantDescription(card.modelData.steamId)
        }
        Connections {
            target: page.installer
            enabled: (card.modelData.steamId ?? "") !== ""
            function onDescriptionReady(appid, text) { if (appid === card.modelData.steamId) card.fetched = text; }
        }

        contentItem: GridLayout {
            // Across in a list: icon, text, menu. Down in a tile.
            columns: page.tiles ? 1 : 3
            columnSpacing: Kirigami.Units.largeSpacing
            rowSpacing: Kirigami.Units.smallSpacing
            AppIcon {
                iconSource: card.modelData.icon ?? ""
                size: page.tiles ? Kirigami.Units.iconSizes.huge : Kirigami.Units.iconSizes.large
                Layout.alignment: page.tiles ? Qt.AlignHCenter : Qt.AlignTop
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                RowLayout {
                    Kirigami.Heading {
                        level: page.tiles ? 4 : 3
                        text: card.modelData.name
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        horizontalAlignment: page.tiles ? Text.AlignHCenter : Text.AlignLeft
                        wrapMode: page.tiles ? Text.Wrap : Text.NoWrap
                        maximumLineCount: page.tiles ? 2 : 1
                        elide: Text.ElideRight
                    }
                    Kirigami.Icon {
                        visible: card.modelData.installed && !page.tiles
                        source: "dialog-ok-apply"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                    QQC2.Label { visible: card.modelData.installed && !page.tiles; text: i18n("Installed"); opacity: 0.7 }
                    StarRating {
                        visible: !page.tiles && page.installer.ratingsEnabled && card.modelData.ratingCount > 0
                        rating: card.modelData.rating
                        count: card.modelData.ratingCount
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: card.summary
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: page.tiles ? 3 : 2
                    elide: Text.ElideRight
                    horizontalAlignment: page.tiles ? Text.AlignHCenter : Text.AlignLeft
                    opacity: 0.8
                }
                // A tile keeps its rating, size and "installed" together under the text.
                Item { Layout.fillHeight: true; visible: page.tiles }
                StarRating {
                    Layout.alignment: Qt.AlignHCenter
                    visible: page.tiles && page.installer.ratingsEnabled && card.modelData.ratingCount > 0
                    rating: card.modelData.rating
                    count: card.modelData.ratingCount
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: page.tiles && text !== ""
                    text: [card.modelData.installed ? i18n("Installed ✓") : "", card.sizeText].filter(t => t !== "").join("  ·  ")
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    opacity: 0.6
                    font: Kirigami.Theme.smallFont
                }
                // A Windows game in the Steam library: how it runs through Proton, by ProtonDB's players.
                ProtonBadge {
                    Layout.alignment: page.tiles ? Qt.AlignHCenter : Qt.AlignLeft
                    service: applicationWindow().protonDb
                    appid: card.modelData.protonAppId ?? ""
                    platform: appid !== "" ? "windows" : ""
                    ask: card.onScreen
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: card.modelData.note ?? ""
                    horizontalAlignment: page.tiles ? Text.AlignHCenter : Text.AlignLeft
                    wrapMode: Text.Wrap
                    opacity: 0.6
                    font: Kirigami.Theme.smallFont
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    readonly property string licence: card.modelData.license
                    visible: !page.tiles && text !== ""
                    text: [card.modelData.publisher, licence.length > 0 ? i18n("Licence: %1", licence) : "",
                           card.sizeText !== "" ? i18n("Size: %1", card.sizeText) : ""].filter(t => t.length > 0).join("  ·  ")
                    elide: Text.ElideRight
                    opacity: 0.6
                    font: Kirigami.Theme.smallFont
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: !page.tiles && card.modelData.newerElsewhere === true
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.neutralTextColor
                    text: i18n("Not an update: %1 has a newer version (%2) than your installed %3 copy (%4)",
                               card.modelData.newerSourceName, card.modelData.newerVersion,
                               card.modelData.installedSourceName, card.modelData.installedVersion)
                }
                Flow {
                    id: badges
                    // In a tile the badges sit in the middle: as wide as they are, up to the tile.
                    readonly property real natural: {
                        let w = 0;
                        for (const c of children) if (c.implicitWidth > 0) w += c.implicitWidth + spacing;
                        return Math.max(0, w - spacing);
                    }
                    Layout.fillWidth: true
                    Layout.maximumWidth: page.tiles ? Math.ceil(natural) + 1 : Number.POSITIVE_INFINITY
                    Layout.alignment: page.tiles ? Qt.AlignHCenter : Qt.AlignLeft
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: card.modelData.members
                        delegate: Row {
                            id: member
                            required property var modelData
                            spacing: 2
                            SourceBadge {
                                source: member.modelData.source
                                text: member.modelData.sourceName
                                      + (member.modelData.installed ? " ✓" : "")
                                      + (member.modelData.recommended ? " ★" : "")
                                      + (member.modelData.confidence < 1 ? " ?" : "")
                                opacity: member.modelData.installed ? 0.6 : 1
                            }
                        }
                    }
                }
            }
            QQC2.ToolButton {
                Layout.alignment: page.tiles ? Qt.AlignRight | Qt.AlignBottom : Qt.AlignTop
                icon.name: "overflow-menu"
                display: QQC2.AbstractButton.IconOnly
                onClicked: cardMenu.popup()
                QQC2.Menu {
                    id: cardMenu
                    Repeater {
                        model: card.modelData.members.length > 1 ? card.modelData.members : []
                        delegate: QQC2.MenuItem {
                            required property var modelData
                            text: i18n("%1 is not the same app…", modelData.sourceName)
                            icon.name: "edit-cut"
                            onTriggered: matchDialog.openNotSame(card.modelData, modelData)
                        }
                    }
                    QQC2.MenuItem {
                        text: i18n("This is the same app as another result…")
                        icon.name: "merge"
                        onTriggered: { page.mergeSource = card.modelData; mergeDialog.open(); }
                    }
                }
            }
        }
    }

    // A new page starts at the top.
    Connections {
        target: page.installer
        function onResultsChanged() { Qt.callLater(() => resultsList.positionViewAtBeginning()); }
    }

    // Rows of cards: a list is one card a row, tiles as many as fit. Only the rows on or near the screen are made, so a
    // page of 250 apps opens as quickly as a page of ten. (A bare list with a scroll bar: inside a ScrollView, making
    // the header resizes the view, which starts making the header again.)
    ListView {
        id: resultsList
        anchors.fill: parent
        clip: true // cards must not draw over the pager below
        QQC2.ScrollBar.vertical: QQC2.ScrollBar { id: vbar }
        // The cards stop short of the scroll bar.
        readonly property real usableWidth: width - (vbar.visible ? vbar.width : 0)
        readonly property int columns: page.tiles
            ? Math.max(1, Math.floor((usableWidth - Kirigami.Units.largeSpacing * 2 + Kirigami.Units.largeSpacing) / (Kirigami.Units.gridUnit * 13 + Kirigami.Units.largeSpacing)))
            : 1
        readonly property var apps: page.installer.results
        model: page.landing ? 0 : Math.ceil(apps.length / columns)
        spacing: Kirigami.Units.largeSpacing
        Accessible.name: i18n("Apps")

        header: Item {
            width: resultsList.usableWidth
            height: headerColumn.implicitHeight + Kirigami.Units.largeSpacing * (headerColumn.implicitHeight > 0 ? 2 : 1)
            ColumnLayout {
                id: headerColumn
                // The same space on the left as on the right.
                x: Kirigami.Units.largeSpacing
                y: Kirigami.Units.largeSpacing
                width: parent.width - Kirigami.Units.largeSpacing * 2
                spacing: Kirigami.Units.largeSpacing

                // Waiting for the catalogue: the page is usable, and says what it is waiting for.
                Kirigami.PlaceholderMessage {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.gridUnit * 2
                    visible: !page.installer.indexKnown || (page.installer.indexBuilding && !page.installer.indexReady)
                    icon.name: "view-refresh"
                    text: page.installer.indexKnown ? i18n("Building the catalogue…") : i18n("Reading the catalogue…")
                    explanation: page.installer.indexKnown
                        ? i18n("Wrangler is listing what pacman, Flatpak and the other sources offer. This takes a minute the first time; the other pages work meanwhile.")
                        : ""
                    QQC2.BusyIndicator {
                        Layout.alignment: Qt.AlignHCenter
                        running: parent.visible
                        Accessible.name: i18n("Loading")
                    }
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: page.installer.indexBuilding && page.installer.indexReady
                    type: Kirigami.MessageType.Information
                    text: i18n("Updating the catalogue… What is listed now is from the last update, and refreshes when this one is done.")
                }
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: page.installer.searching
                    running: visible
                    Accessible.name: i18n("Searching")
                }
                // Landing: nothing typed and no category chosen yet, so offer the categories to explore.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: page.landing && !page.installer.searching && page.installer.indexKnown
                         && !(page.installer.indexBuilding && !page.installer.indexReady)
                    spacing: Kirigami.Units.largeSpacing
                    Kirigami.Heading { level: 2; text: i18n("Explore by category") }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        text: i18n("One card per app, with every way to get it. You always see what an install will add before anything happens. Or search above.")
                    }
                    Flow {
                        id: tiles
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.largeSpacing
                        readonly property real tileWidth: Math.max(Kirigami.Units.gridUnit * 11, (width - spacing * 3) / 4)
                        Repeater {
                            model: page.categoryList
                            delegate: Kirigami.AbstractCard {
                                id: tile
                                required property var modelData
                                width: Math.floor(tiles.tileWidth)
                                showClickFeedback: true
                                enabled: modelData.count > 0
                                opacity: enabled ? 1 : 0.5
                                onClicked: page.openCategory(modelData.key, modelData.name)
                                Accessible.name: modelData.key === "other" ? i18np("%2, %1 package", "%2, %1 packages", modelData.count, modelData.name) : i18np("%2, %1 app", "%2, %1 apps", modelData.count, modelData.name)
                                contentItem: RowLayout {
                                    spacing: Kirigami.Units.largeSpacing
                                    Kirigami.Icon {
                                        source: tile.modelData.icon
                                        fallback: "applications-other"
                                        Layout.preferredWidth: Kirigami.Units.iconSizes.large
                                        Layout.preferredHeight: Kirigami.Units.iconSizes.large
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        QQC2.Label { Layout.fillWidth: true; text: tile.modelData.name; font.bold: true; elide: Text.ElideRight }
                                        QQC2.Label { text: tile.modelData.key === "other" ? i18np("%1 package", "%1 packages", tile.modelData.count) : i18np("%1 app", "%1 apps", tile.modelData.count); opacity: 0.7 }
                                    }
                                }
                            }
                        }
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        font: Kirigami.Theme.smallFont
                        visible: page.categoryList.length > 0
                        text: i18n("The catalogue lists %1 entries. The same app offered by pacman, Flatpak and AppImage is one app here, an app can sit in several categories, and plain packages with no category (libraries, tools, drivers) are under “Packages & libraries”. Snap and AUR results are only searched, not listed.", page.installer.indexInfo.split(" ")[0])
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: page.categoryList.length > 0 && page.categoryList.every(c => c.count === 0)
                        wrapMode: Text.Wrap
                        text: i18n("The catalogue has no category information yet. Build it from the Settings page.")
                    }
                }
                Kirigami.PlaceholderMessage {
                    Layout.fillWidth: true
                    visible: page.installer.results.length === 0 && !page.installer.searching
                             && (page.activeCategory !== "" || page.installer.query.length >= 2)
                    icon.name: "edit-find"
                    text: page.activeCategory !== "" ? i18n("No apps match here") : i18n("Nothing found for “%1”", page.installer.query)
                    explanation: page.activeCategory !== ""
                        ? (page.installer.filterActive ? i18n("Try loosening the filters, or pick another category.")
                                                       : i18n("Clear the filter, or pick another category."))
                        : (page.installer.filterActive ? i18n("Try loosening the filters, or fewer words.")
                                                       : i18n("Try fewer words, or check which sources are enabled in Settings."))
                }
            }
        }
        footer: Item { width: 1; height: Kirigami.Units.largeSpacing }

        delegate: Item {
            id: row
            required property int index
            width: resultsList.usableWidth
            implicitHeight: cells.implicitHeight
            RowLayout {
                id: cells
                // The same space on the left as on the right.
                x: Kirigami.Units.largeSpacing
                width: parent.width - Kirigami.Units.largeSpacing * 2
                height: parent.height
                spacing: Kirigami.Units.largeSpacing
                Repeater {
                    model: resultsList.columns
                    delegate: Item {
                        id: cell
                        required property int index
                        // The last row of tiles may be short: its empty places keep the tiles the same width.
                        readonly property var app: resultsList.apps[row.index * resultsList.columns + index] ?? null
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        implicitHeight: cardLoader.item ? cardLoader.item.implicitHeight : 0
                        Loader {
                            id: cardLoader
                            anchors.fill: parent
                            active: cell.app !== null
                            sourceComponent: Component {
                                AppCard {
                                    modelData: cell.app
                                    rowItem: row
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    MatchReportDialog {
        id: matchDialog
        installer: page.installer
    }

    Kirigami.Dialog {
        id: mergeDialog
        title: i18n("Same app as…")
        standardButtons: Kirigami.Dialog.Cancel
        preferredWidth: Kirigami.Units.gridUnit * 24
        ColumnLayout {
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.mergeSource ? i18n("Put “%1” and the app you pick on one card.", page.mergeSource.name) : ""
            }
            Repeater {
                model: page.installer.results.filter(r => page.mergeSource && r.key !== page.mergeSource.key)
                delegate: QQC2.ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.name + "  (" + modelData.members.map(m => m.sourceName).join(", ") + ")"
                    onClicked: { mergeDialog.close(); matchDialog.openSame(page.mergeSource, modelData); }
                }
            }
        }
    }
}

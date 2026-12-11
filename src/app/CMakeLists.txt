# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

qt_add_executable(wrangler main.cpp)

qt_add_qml_module(wrangler
    URI net.tonyayre.wrangler
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/InstalledPage.qml
        qml/PlaceholderPage.qml
        qml/SourceBadge.qml
        qml/MatchReportDialog.qml
        qml/StarRating.qml qml/SuggestionTile.qml
        qml/AppIcon.qml
        qml/OverviewPage.qml
        qml/DetailPage.qml
        qml/DetailInfoTab.qml
        qml/AppDetailsView.qml qml/PermissionList.qml
        qml/ProtonBadge.qml
        qml/DependenciesTab.qml
        qml/WhyTab.qml
        qml/GraphView.qml
        qml/MapPage.qml
        qml/AppImagesPage.qml
        qml/AppImageCard.qml
        qml/CleanupPage.qml
        qml/SourcesTab.qml
        qml/SourceSwitchDialog.qml
        qml/SourceComparePage.qml
        qml/ActivityPage.qml
        qml/JobPage.qml
        qml/SourcesPage.qml
        qml/RemovalDialog.qml
        qml/BrowsePage.qml
        qml/SourceChooserDialog.qml
        qml/SettingsPage.qml
        qml/UpdatesPage.qml
        qml/HistoryTab.qml
    SOURCES
        qmltypes.h
        GraphEdgesItem.h GraphEdgesItem.cpp
        UpdateTray.h UpdateTray.cpp
        RestartNotifier.h RestartNotifier.cpp
        KonsoleLauncher.h KonsoleLauncher.cpp
        CoreTranslator.h
        MapView.h MapView.cpp
)

target_compile_definitions(wrangler PRIVATE WRANGLER_VERSION="${PROJECT_VERSION}")
target_link_libraries(wrangler PRIVATE
    wrangler-core
    Qt6::DBus Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::CoreAddons KF6::I18n KF6::I18nQml KF6::Crash KF6::Notifications KF6::StatusNotifierItem KF6::Parts KF6::DBusAddons
)

install(TARGETS wrangler ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

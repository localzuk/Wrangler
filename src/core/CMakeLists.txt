# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(wrangler-core STATIC
    model/Types.h model/Types.cpp
    model/Item.h
    model/IconSource.h model/IconSource.cpp
    model/InstallPlan.h
    model/ItemListModel.h model/ItemListModel.cpp
    model/InventoryFilterModel.h model/InventoryFilterModel.cpp
    categorise/DesktopFile.h categorise/DesktopFile.cpp
    catalog/CatalogTypes.h
    catalog/CatalogIndex.h catalog/CatalogIndex.cpp
    catalog/AppDetails.h catalog/AppDetails.cpp
    catalog/Matcher.h catalog/Matcher.cpp
    catalog/Homepage.h catalog/Homepage.cpp
    catalog/MatchReport.h catalog/MatchReport.cpp
    catalog/BrowseFilter.h catalog/BrowseFilter.cpp
    catalog/Ratings.h catalog/Ratings.cpp
    catalog/SteamDescriptions.h catalog/SteamDescriptions.cpp
    catalog/CatalogCategories.h catalog/CatalogCategories.cpp
    catalog/RunnerSearch.h catalog/RunnerSearch.cpp
    catalog/SnapCatalog.h catalog/SnapCatalog.cpp
    catalog/HubFeed.h catalog/HubFeed.cpp
    appimage/HubInstallJob.h appimage/HubInstallJob.cpp
    catalog/CatalogService.h catalog/CatalogService.cpp
    appimage/AppImageInfo.h appimage/AppImageInfo.cpp
    appimage/AppImagePaths.h appimage/AppImagePaths.cpp
    appimage/AppImageManager.h appimage/AppImageManager.cpp
    appimage/AppImageUpdater.h appimage/AppImageUpdater.cpp
    appimage/AppImageController.h appimage/AppImageController.cpp
    aur/AurRpc.h aur/AurRpc.cpp
    aur/PkgbuildReview.h aur/PkgbuildReview.cpp
    aur/AurInstall.h aur/AurInstall.cpp
    updates/NewsFeed.h updates/NewsFeed.cpp
    updates/RestartMonitor.h updates/RestartMonitor.cpp
    history/HistoryEntry.h history/HistoryEntry.cpp
    jobs/Job.cpp
    jobs/JobQueue.h jobs/JobQueue.cpp
    jobs/KAuthJob.h jobs/KAuthJob.cpp
    jobs/Executors.h jobs/Executors.cpp
    graph/RemovalPlanner.h graph/RemovalPlanner.cpp
    graph/SystemGraph.h graph/SystemGraph.cpp
    graph/EgoGraph.h graph/EgoGraph.cpp
    graph/GraphLayout.h graph/GraphLayout.cpp
    model/RemovalController.h model/RemovalController.cpp
    model/Preferences.h model/Preferences.cpp
    model/HistoryModel.h model/HistoryModel.cpp
    model/UpdateController.h model/UpdateController.cpp
    model/InstallController.h model/InstallController.cpp
    model/SourceReview.h model/SourceReview.cpp
    model/AppDetailsService.h model/AppDetailsService.cpp
    model/AboutInfo.h model/AboutInfo.cpp
    model/SettingsFile.h model/SettingsFile.cpp
    model/SourceSetup.h model/SourceSetup.cpp
    model/GamesController.h model/GamesController.cpp
    games/GameScanner.h games/GameScanner.cpp
    games/SteamLibrary.h games/SteamLibrary.cpp
    games/ProtonDb.h games/ProtonDb.cpp
    model/PlanGraphModel.h model/PlanGraphModel.cpp
    model/DependencyGraphModel.h model/DependencyGraphModel.cpp
    graph/MapLayout.h graph/MapLayout.cpp
    graph/AppEntities.h graph/AppEntities.cpp
    categorise/Yaml.h categorise/Yaml.cpp
    categorise/Categoriser.h categorise/Categoriser.cpp
    backends/CompositeBackend.h backends/CompositeBackend.cpp
    backends/alpm/AlpmBackend.h backends/alpm/AlpmBackend.cpp
    backends/flatpak/FlatpakBackend.h backends/flatpak/FlatpakBackend.cpp
    backends/snap/SnapBackend.h backends/snap/SnapBackend.cpp
    backends/snap/SnapOps.h backends/snap/SnapOps.cpp
    backends/flatpak/FlatpakOps.h backends/flatpak/FlatpakOps.cpp
    backends/flatpak/FlatpakPermissions.h backends/flatpak/FlatpakPermissions.cpp
    backends/appimage/AppImageBackend.h backends/appimage/AppImageBackend.cpp
    backends/games/GamesBackend.h backends/games/GamesBackend.cpp
    backends/containers/ContainerBackend.h backends/containers/ContainerBackend.cpp
    backends/unmanaged/UnmanagedBackend.h backends/unmanaged/UnmanagedBackend.cpp
    unmanaged/UnmanagedScanner.h unmanaged/UnmanagedScanner.cpp
    model/UnmanagedController.h model/UnmanagedController.cpp
    containers/ContainerEngine.h containers/ContainerEngine.cpp
    containers/ContainerJobs.h containers/ContainerJobs.cpp
    model/ContainerController.h model/ContainerController.cpp
    jobs/Job.h jobs/PendingWork.h
    backends/Backend.h
    backends/fake/FakeBackend.h backends/fake/FakeBackend.cpp
)
set_target_properties(wrangler-core PROPERTIES POSITION_INDEPENDENT_CODE ON AUTOMOC ON)
target_include_directories(wrangler-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
pkg_check_modules(YAML REQUIRED IMPORTED_TARGET yaml-0.1)
pkg_check_modules(GVC REQUIRED IMPORTED_TARGET libgvc libcgraph)
pkg_check_modules(FLATPAK REQUIRED IMPORTED_TARGET flatpak)
find_package(AppStreamQt REQUIRED)

# GLib headers use identifiers Qt's keyword macros would clobber.
target_compile_definitions(wrangler-core PRIVATE QT_NO_KEYWORDS)
target_link_libraries(wrangler-core PUBLIC Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Network Qt6::Sql KF6::I18n
    PUBLIC wrangler-alpm-ops
    PRIVATE PkgConfig::ALPM KF6::AuthCore KF6::CoreAddons PkgConfig::FLATPAK PkgConfig::YAML PkgConfig::GVC AppStreamQt)

qt_add_resources(wrangler-core wrangler_rules PREFIX /wrangler BASE ${CMAKE_SOURCE_DIR}/data FILES ${CMAKE_SOURCE_DIR}/data/categories.yaml ${CMAKE_SOURCE_DIR}/data/snap-appstream-map.yaml ${CMAKE_SOURCE_DIR}/data/app-aliases.yaml ${CMAKE_SOURCE_DIR}/data/app-apart.yaml)

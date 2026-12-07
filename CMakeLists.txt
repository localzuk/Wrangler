# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.24)
project(Wrangler VERSION 0.19.0 LANGUAGES CXX)

set(QT_MIN_VERSION 6.6)
set(KF_MIN_VERSION 6.0)

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMSetupVersion)
include(FeatureSummary)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Concurrent DBus Network Sql Gui Widgets Qml Quick QuickControls2 Test)
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS CoreAddons I18n Crash Kirigami Auth Notifications StatusNotifierItem Parts DBusAddons)

qt_standard_project_setup(REQUIRES ${QT_MIN_VERSION})
qt_policy(SET QTP0004 NEW)
add_definitions(-DTRANSLATION_DOMAIN=\"wrangler\")

find_package(PkgConfig REQUIRED)
pkg_check_modules(ALPM REQUIRED IMPORTED_TARGET libalpm)
add_subdirectory(src/helper)
add_subdirectory(src/core)
add_subdirectory(src/app)

# The KRunner plugin is optional.
find_package(KF6Runner ${KF_MIN_VERSION} QUIET)
if(KF6Runner_FOUND)
    add_subdirectory(src/krunner)
else()
    message(STATUS "KF6Runner not found: the KRunner plugin will not be built")
endif()

option(BUILD_TESTING "Build unit tests" ON)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()

install(FILES data/net.tonyayre.wrangler.desktop data/net.tonyayre.wrangler.appimage.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES data/net.tonyayre.wrangler.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
install(FILES data/icons/net.tonyayre.wrangler.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
# A redrawn small size, so menus and the task bar do not shrink the detailed one to a blur.
install(FILES data/icons/apps/16/net.tonyayre.wrangler.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/16x16/apps)
# Monochrome Breeze-style icons for the sidebar, buttons and tray; they take the colour scheme's text colour.
foreach(size 16 22)
    file(GLOB _wrangler_actions ${CMAKE_CURRENT_SOURCE_DIR}/data/icons/actions/${size}/*.svg)
    install(FILES ${_wrangler_actions} DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/${size}x${size}/actions)
endforeach()
install(FILES LICENSES/GPL-3.0-or-later.txt DESTINATION ${KDE_INSTALL_DATADIR}/licenses/wrangler)
install(FILES data/wrangler.notifyrc DESTINATION ${KDE_INSTALL_KNOTIFYRCDIR})
# Dolphin right-click action for AppImages, and the MIME association offered under "Open With".
install(FILES data/wrangler-appimage-servicemenu.desktop DESTINATION ${KDE_INSTALL_DATADIR}/kio/servicemenus)

# Translations: po/<lang>/wrangler.po files are compiled and installed when present (see po/README.md).
ki18n_install(po)

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)

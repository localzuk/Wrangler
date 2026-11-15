# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

# KRunner plugin: type an app's name in KRunner, pick "Install or manage" and Wrangler opens its source chooser.
# Optional: only built when KF6Runner is available.
kcoreaddons_add_plugin(krunner_wrangler INSTALL_NAMESPACE "kf6/krunner" SOURCES wranglerrunner.cpp)
target_link_libraries(krunner_wrangler PRIVATE KF6::Runner KF6::I18n KF6::CoreAddons wrangler-core)

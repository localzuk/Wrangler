# SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
# SPDX-License-Identifier: GPL-3.0-or-later

# The part that changes the pacman database. Kept separate and small: it runs as root.
add_library(wrangler-alpm-ops STATIC AlpmOps.h AlpmInternal.h AlpmOps.cpp AlpmInstall.cpp
    FlatpakSystem.h FlatpakSystem.cpp)
set_target_properties(wrangler-alpm-ops PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(wrangler-alpm-ops PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(wrangler-alpm-ops PUBLIC Qt6::Core PRIVATE PkgConfig::ALPM)

# The KAuth helper. It is built with everything else, but only becomes usable once installed with the
# system (helper binary, D-Bus service and polkit policy); that needs root and is the user's call.
add_executable(wrangler-alpm-helper main.cpp)
target_link_libraries(wrangler-alpm-helper PRIVATE wrangler-alpm-ops KF6::AuthCore Qt6::Core)
install(TARGETS wrangler-alpm-helper DESTINATION ${KAUTH_HELPER_INSTALL_DIR})
kauth_install_helper_files(wrangler-alpm-helper net.tonyayre.wrangler.alpm root)
kauth_install_actions(net.tonyayre.wrangler.alpm net.tonyayre.wrangler.alpm.actions)

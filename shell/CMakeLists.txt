# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# File-manager integration (SPEC §8.4): the launcher entry with its MIME types and "Upload" action, the Dolphin service
# menu. The Nautilus script is installed per user from Settings › File manager (Nautilus has no system folder for it).
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(FILES linux/com.nextcloud.photos.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(PROGRAMS linux/dolphin/com.nextcloud.photos.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
endif()

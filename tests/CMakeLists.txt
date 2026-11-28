# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

function(ncp_add_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN} Qt6::Test ncp_settings)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

ncp_add_test(test_model ncp_net)
ncp_add_test(test_dav ncp_net)
ncp_add_test(test_timeline ncp_domain)
ncp_add_test(test_store ncp_store)

# Discover (memories, search, command palette, app lock).
ncp_add_test(test_memories ncp_domain)
ncp_add_test(test_search ncp_domain)
ncp_add_test(test_applock ncp_core)
ncp_add_test(test_discover_store ncp_store)
ncp_add_test(test_notifications ncp_net)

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
ncp_add_test(test_media ncp_media) # core-finish
ncp_add_test(test_outbox ncp_store) # core-finish
ncp_add_test(test_diagnostics ncp_core) # core-finish
ncp_add_test(test_trashbin ncp_net) # core-finish
ncp_add_test(test_metadata ncp_domain) # core-finish
ncp_add_test(test_cleanup ncp_domain) # core-finish

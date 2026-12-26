# ── All tests link against the core static library ─────────────────────
function(add_tv_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(${NAME} PRIVATE tv_core GTest::gtest_main pthread)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

add_tv_test(test_tempfile)
add_tv_test(test_chunk_config)
add_tv_test(test_config)
add_tv_test(test_models)
add_tv_test(test_retention)
add_tv_test(test_incremental)

# F-8 behavioural suite: needs F-13(a)'s FakeTransport + seam, so it
# registers only where both branches are present.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
    add_executable(test_chunk_push_pull test_chunk_push_pull.cpp)
    target_include_directories(test_chunk_push_pull PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_chunk_push_pull PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_chunk_push_pull COMMAND test_chunk_push_pull)
endif()
# F-12: read-path integrity suite — needs F-13(a)'s FakeTransport +
# seam, so it registers only where both branches are present.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
    add_executable(test_read_path_integrity test_read_path_integrity.cpp)
    target_include_directories(test_read_path_integrity PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_read_path_integrity PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_read_path_integrity COMMAND test_read_path_integrity)
endif()
# F-19a: pull retry/resume suite — same FakeTransport requirement.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
    add_executable(test_pull_resume test_pull_resume.cpp)
    target_include_directories(test_pull_resume PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_pull_resume PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_pull_resume COMMAND test_pull_resume)
endif()
# F-14b: incremental snapshot round-trip — same FakeTransport requirement.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
    add_executable(test_backup_incremental test_backup_incremental.cpp)
    target_include_directories(test_backup_incremental PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_backup_incremental PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_backup_incremental COMMAND test_backup_incremental)
endif()
add_tv_test(test_channel_validation)

# F-17: exit-code matrix scenarios (need the F-13(b) CLI harness;
# registers where both branches are present).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_harness.py)
    foreach(sc exit_bad_subcommand exit_missing_required_arg exit_help_zero
               exit_version_zero exit_whoami_unauthenticated exit_logout_zero)
        add_test(NAME cli_${sc}
            COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/cli/exit_code_scenarios.py
                    $<TARGET_FILE:televault> ${sc})
    endforeach()
endif()

# F-9: helper binary + PTY/pipe scenarios for read_secret_line.
add_executable(test_secret_prompt test_secret_prompt.cpp)
target_include_directories(test_secret_prompt PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_secret_prompt PRIVATE tv_core pthread)
add_test(NAME secret_line_not_echoed
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pty/test_secret_prompt.py pty_echo
            $<TARGET_FILE:test_secret_prompt>)
add_test(NAME secret_line_pipe_fallback
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pty/test_secret_prompt.py pipe
            $<TARGET_FILE:test_secret_prompt>)

# F-1: the fetched TDLib must carry the KTLS patch (script test against
# the populated FetchContent source; only meaningful for fetched builds).
if(TV_BUILD_TDLIB AND tdlib_SOURCE_DIR)
    add_test(NAME ktls_patch_presence
        COMMAND ${CMAKE_COMMAND} -DTD_SOURCE_DIR=${tdlib_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_ktls_patch.cmake)
endif()
add_tv_test(test_retry)
add_tv_test(test_crypto)
add_tv_test(test_compression)
add_tv_test(test_chunker)
add_tv_test(test_async_stress)
add_tv_test(test_m2_stress)
add_tv_test(test_schedule)
add_tv_test(test_gc)
add_tv_test(test_qr)
# F-13(e) Seam B spike: drives a real TelegramClient over a scripted
# TDLib boundary — only meaningful in the TDLib build.
if(TV_BUILD_TDLIB)
    add_executable(test_td_boundary_spike test_td_boundary_spike.cpp)
    target_include_directories(test_td_boundary_spike PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_td_boundary_spike PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_td_boundary_spike COMMAND test_td_boundary_spike)
    add_executable(test_cancellation test_cancellation.cpp)
    target_include_directories(test_cancellation PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_cancellation PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_cancellation COMMAND test_cancellation)
    add_executable(test_tv1_decode test_tv1_decode.cpp)
    target_include_directories(test_tv1_decode PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_tv1_decode PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_tv1_decode COMMAND test_tv1_decode)
    add_executable(test_download_callbacks test_download_callbacks.cpp)
    target_include_directories(test_download_callbacks PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_download_callbacks PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_download_callbacks COMMAND test_download_callbacks)
endif()
# F-11: ShareServer suite — needs F-13(a)'s FakeTransport, so it
# registers only where the seam is present.
if(TV_BUILD_WEBDAV AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
    add_executable(test_share_server test_share_server.cpp)
    target_include_directories(test_share_server PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_share_server PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_share_server COMMAND test_share_server)
endif()
# ScheduleManager::run() drives BackupEngine, and gc drives TeleVault /
# TelegramClient. Those live in tv_app (real defs with TDLib, stubs
# without), so link it unconditionally — CI builds with TDLib off.
target_link_libraries(test_schedule PRIVATE tv_app)
target_link_libraries(test_gc PRIVATE tv_app)

# F-13a: FakeTransport contract + the §2 index-isolation invariant suite.
# Both link tv_app (real IndexManager/BackupEngine/TeleVault over the fake).
add_executable(test_fake_transport test_fake_transport.cpp)
target_include_directories(test_fake_transport PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_fake_transport PRIVATE tv_app tv_core GTest::gtest_main pthread)
add_test(NAME test_fake_transport COMMAND test_fake_transport)

add_executable(test_index_isolation test_index_isolation.cpp)
target_include_directories(test_index_isolation PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_index_isolation PRIVATE tv_app tv_core GTest::gtest_main pthread)
add_test(NAME test_index_isolation COMMAND test_index_isolation)
# F-13b: binary-level CLI harness — one ctest per scenario.
add_test(NAME cli_version_matches
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_harness.py version_matches
            $<TARGET_FILE:televault> ${PROJECT_VERSION})
add_test(NAME cli_whoami_unauthenticated
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_harness.py whoami_unauthenticated
            $<TARGET_FILE:televault>)
add_test(NAME cli_parse_error_exit_code
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_harness.py parse_error_exit_code
            $<TARGET_FILE:televault>)
# F-5's regression scenario (registered now that F-5's fix is written).
add_test(NAME cli_logout_clears_state
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_harness.py logout_clears_state
            $<TARGET_FILE:televault>)

# F-13c: PTY harness driver self-test (echo round-trip + resize delivery).
add_test(NAME pty_self_test
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pty/pty_harness.py self_test)

add_executable(m2_cross_helper m2_cross_helper.cpp)
target_include_directories(m2_cross_helper PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(m2_cross_helper PRIVATE tv_core pthread)

if(TV_BUILD_TUI)
    add_executable(test_tui test_tui.cpp)
    target_include_directories(test_tui PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(test_tui PRIVATE tv_app tv_core GTest::gtest_main pthread)
    add_test(NAME test_tui COMMAND test_tui)
endif()

add_executable(bench_throughput bench_throughput.cpp)
target_include_directories(bench_throughput PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_throughput PRIVATE tv_core pthread)

if(TV_BUILD_GUI AND Qt6_FOUND)
    set(CMAKE_AUTOMOC ON)
    add_executable(test_gui_models
        test_gui_models.cpp
        ../src/gui/file_list_model.cpp
        ../src/gui/transfer_model.cpp
    )
    target_include_directories(test_gui_models PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/gui)
    target_link_libraries(test_gui_models PRIVATE Qt6::Core GTest::gtest_main pthread)
    add_test(NAME test_gui_models COMMAND test_gui_models)
endif()


# F-22 regression scenarios (PTY, demo mode, on the F-13c driver).
# The driver (pty_harness.py) lands with F-13b/c; these registrations
# take effect where both are present.
if(TV_BUILD_TUI)
foreach(scen s01_name_column s02_auth_buttons s04_upload s04b_upload_reopen
             s04c_upload_qpath
             s05_download s06_trash_lifecycle s08b_resize_during_transfer
             s09_boundary_40x10 s11_invalid_path)
    add_test(NAME pty_${scen}
        COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pty/scenarios_tui.py ${scen}
                $<TARGET_FILE:televault>)
endforeach()
endif()

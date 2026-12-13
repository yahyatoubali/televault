# ── All tests link against the core static library ─────────────────────
function(add_tv_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(${NAME} PRIVATE tv_core GTest::gtest_main pthread)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

add_tv_test(test_models)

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
add_tv_test(test_retry)
add_tv_test(test_crypto)
add_tv_test(test_compression)
add_tv_test(test_chunker)
add_tv_test(test_async_stress)
add_tv_test(test_m2_stress)
add_tv_test(test_schedule)
add_tv_test(test_gc)
add_tv_test(test_qr)
# F-11: ShareServer suite — needs F-13(a)'s FakeTransport, so it
# registers only where the seam is present.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/fake_transport.hpp)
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


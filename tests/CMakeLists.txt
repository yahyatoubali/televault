# ── All tests link against the core static library ─────────────────────
function(add_tv_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(${NAME} PRIVATE tv_core GTest::gtest_main pthread)
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

add_tv_test(test_models)
add_tv_test(test_retry)
add_tv_test(test_crypto)
add_tv_test(test_compression)
add_tv_test(test_chunker)
add_tv_test(test_async_stress)
add_tv_test(test_m2_stress)
add_tv_test(test_schedule)
add_tv_test(test_gc)
add_tv_test(test_qr)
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


# F-22 regression scenarios (PTY, demo mode, on the F-13c driver).
# The driver (pty_harness.py) lands with F-13b/c; these registrations
# take effect where both are present.
foreach(scen s01_name_column s02_auth_buttons s04_upload s04b_upload_reopen
             s05_download s06_trash_lifecycle s08b_resize_during_transfer
             s09_boundary_40x10 s11_invalid_path)
    add_test(NAME pty_${scen}
        COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pty/scenarios_tui.py ${scen}
                $<TARGET_FILE:televault>)
endforeach()

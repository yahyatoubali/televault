set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(GUI_SOURCES
    main.cpp
    cli_bridge.cpp
    file_list_model.cpp
    transfer_model.cpp
    resources.qrc
)

set(GUI_HEADERS
    cli_bridge.hpp
    file_list_model.hpp
    transfer_model.hpp
)

add_executable(televault-gui ${GUI_SOURCES} ${GUI_HEADERS})

target_compile_definitions(televault-gui PRIVATE TELEVAULT_VERSION=\"${PROJECT_VERSION}\")

target_link_libraries(televault-gui PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Widgets
    Qt6::Svg
)

install(TARGETS televault-gui DESTINATION bin)
install(FILES resources/televault-gui.desktop DESTINATION share/applications)
install(FILES resources/televault-gui.svg DESTINATION share/icons/hicolor/scalable/apps)
install(CODE "
    execute_process(COMMAND \${CMAKE_COMMAND} -E create_symlink televault-gui \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/tvt-gui\")
")

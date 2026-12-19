add_subdirectory(platform)
add_executable(camera-ui
    main.cpp
    camera_window.cpp
    camera_window.h
    soft_keyboard.cpp
    soft_keyboard.h
    wifi_manager.cpp
    wifi_manager.h
    media_client.cpp
    media_client.h)
set_target_properties(camera-ui PROPERTIES AUTOMOC ON)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
target_link_libraries(camera-ui PRIVATE Qt5::Widgets service_ipc PkgConfig::GIO)
add_dependencies(camera-ui qtspi)
target_compile_definitions(camera-ui PRIVATE
    TSPI_PLUGIN_RELATIVE="../${CMAKE_INSTALL_LIBDIR}/qt/plugins")
install(TARGETS camera-ui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

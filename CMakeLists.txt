cmake_minimum_required(VERSION 3.24)
project(CachyVPN VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core DBus Qml Network)

add_executable(cachyvpn-daemon
    src/main.cpp src/manager.cpp src/manager.h src/routing.cpp src/profile.cpp src/profile.h
    src/subscription.cpp src/subscription.h)
target_link_libraries(cachyvpn-daemon PRIVATE Qt6::Core Qt6::DBus Qt6::Network)

add_library(cachyvpnqml MODULE
    qmlbackend/plugin.cpp qmlbackend/vpnclient.cpp qmlbackend/vpnclient.h
    src/routing.cpp src/profile.cpp src/profile.h src/subscription.cpp src/subscription.h)
set_target_properties(cachyvpnqml PROPERTIES OUTPUT_NAME "cachyvpnqml")
target_include_directories(cachyvpnqml PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(cachyvpnqml PRIVATE Qt6::Core Qt6::DBus Qt6::Qml Qt6::Network)

install(TARGETS cachyvpn-daemon RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS cachyvpnqml LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/qt6/qml/org/cachyvpn/controller)
install(FILES qmlbackend/qmldir DESTINATION ${CMAKE_INSTALL_LIBDIR}/qt6/qml/org/cachyvpn/controller)
install(FILES plasmoid/contents/icons/cachyvpn.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(DIRECTORY plasmoid/ DESTINATION ${CMAKE_INSTALL_DATADIR}/plasma/plasmoids/org.cachyvpn.widget)
install(FILES packaging/cachyvpn.service DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/system)
install(FILES packaging/org.cachyvpn.Manager1.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/system.d)
install(FILES packaging/org.cachyvpn.policy DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)

if(BUILD_TESTING)
    add_executable(cachyvpn-tests tests/test_profiles.cpp src/routing.cpp src/profile.cpp src/profile.h
        src/subscription.cpp src/subscription.h)
    target_include_directories(cachyvpn-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(cachyvpn-tests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME profile_parser_and_config COMMAND cachyvpn-tests)

    add_executable(cachyvpn-audit-subscription tests/audit_subscription.cpp src/routing.cpp src/profile.cpp src/subscription.cpp)
    target_include_directories(cachyvpn-audit-subscription PRIVATE src)
    target_link_libraries(cachyvpn-audit-subscription PRIVATE Qt6::Core Qt6::Network)

    add_executable(cachyvpn-manager-tests tests/test_manager.cpp src/manager.cpp src/manager.h src/routing.cpp src/profile.cpp src/subscription.cpp)
    target_include_directories(cachyvpn-manager-tests PRIVATE src)
    target_link_libraries(cachyvpn-manager-tests PRIVATE Qt6::Core Qt6::DBus Qt6::Network)
    add_test(NAME manager_lifecycle COMMAND dbus-run-session -- bash -c
        "export DBUS_SYSTEM_BUS_ADDRESS=\"$DBUS_SESSION_BUS_ADDRESS\"; exec \"$@\"" -- $<TARGET_FILE:cachyvpn-manager-tests>)
    set_tests_properties(manager_lifecycle PROPERTIES TIMEOUT 65)
    set(CACHYVPN_XRAY_TEST_BINARY xray CACHE STRING "Optional Xray executable for offline/loopback tests")
    foreach(engine singbox xray)
        add_test(NAME core_loopback_${engine} COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_core_loopback.py
            --test-binary $<TARGET_FILE:cachyvpn-tests> --xray ${CACHYVPN_XRAY_TEST_BINARY} --engine ${engine})
        set_tests_properties(core_loopback_${engine} PROPERTIES TIMEOUT 65 SKIP_RETURN_CODE 77)
    endforeach()

    add_test(NAME resource_routing_loopback COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_resource_routing.py
        --test-binary $<TARGET_FILE:cachyvpn-tests> --xray ${CACHYVPN_XRAY_TEST_BINARY})
    set_tests_properties(resource_routing_loopback PROPERTIES TIMEOUT 90)

endif()

option(CACHYVPN_UI_AUDIT "Build optional Plasma rendering audit" OFF)
if(CACHYVPN_UI_AUDIT)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Quick)
    find_package(Plasma REQUIRED)
    find_package(PlasmaQuick REQUIRED)
    add_executable(cachyvpn-render tests/render_widget.cpp)
    target_link_libraries(cachyvpn-render PRIVATE Qt6::Widgets Qt6::Quick Qt6::DBus Plasma::Plasma Plasma::PlasmaQuick)
    if(BUILD_TESTING)
        add_test(NAME qml_runtime_themes COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_qml_runtime.py
            --renderer $<TARGET_FILE:cachyvpn-render> --manager $<TARGET_FILE:cachyvpn-manager-tests>
            --plugin $<TARGET_FILE:cachyvpnqml> --source ${CMAKE_CURRENT_SOURCE_DIR}
            --output ${CMAKE_CURRENT_BINARY_DIR}/ui-audit)
        set_tests_properties(qml_runtime_themes PROPERTIES TIMEOUT 65)
        add_test(NAME qml_routing_editor COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_qml_runtime.py --editor-only
            --renderer $<TARGET_FILE:cachyvpn-render> --manager $<TARGET_FILE:cachyvpn-manager-tests>
            --plugin $<TARGET_FILE:cachyvpnqml> --source ${CMAKE_CURRENT_SOURCE_DIR}
            --output ${CMAKE_CURRENT_BINARY_DIR}/ui-editor)
        set_tests_properties(qml_routing_editor PROPERTIES TIMEOUT 25)
    endif()
endif()

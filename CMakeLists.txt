cmake_minimum_required(VERSION 3.24)
project(CachyVPN VERSION 0.5.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core DBus Network)

add_executable(cachyvpn-daemon
    src/main.cpp src/manager.cpp src/manager.h src/routing.cpp src/profile.cpp src/profile.h
    src/subscription.cpp src/subscription.h)
target_link_libraries(cachyvpn-daemon PRIVATE Qt6::Core Qt6::DBus Qt6::Network)

add_executable(grimhook-vpn-client
    client/main.cpp client/bridge.cpp client/bridge.h
    client/vpnclient.cpp client/vpnclient.h
    src/routing.cpp src/profile.cpp src/subscription.cpp)
target_include_directories(grimhook-vpn-client PRIVATE src client)
target_compile_definitions(grimhook-vpn-client PRIVATE GRIMHOOK_VERSION="${PROJECT_VERSION}")
target_link_libraries(grimhook-vpn-client PRIVATE Qt6::Core Qt6::DBus Qt6::Network)

install(TARGETS cachyvpn-daemon grimhook-vpn-client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/org.grimhook.VpnClient1.service DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
option(CACHYVPN_INSTALL_WIDGET "Install the QML widget alongside the backend" ON)
if(CACHYVPN_INSTALL_WIDGET)
install(FILES plasmoid/contents/icons/cachyvpn.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(DIRECTORY plasmoid/ DESTINATION ${CMAKE_INSTALL_DATADIR}/plasma/plasmoids/org.cachyvpn.widget)
endif()
install(FILES packaging/cachyvpn.service DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/system)
install(FILES packaging/org.cachyvpn.Manager1.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/system.d)
install(FILES packaging/org.cachyvpn.policy DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)

if(BUILD_TESTING)
    add_test(NAME backend_installer COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_backend_installer.py)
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
    add_test(NAME client_bridge COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_client_bridge.py
        --manager $<TARGET_FILE:cachyvpn-manager-tests> --bridge $<TARGET_FILE:grimhook-vpn-client>)
    set_tests_properties(client_bridge PROPERTIES TIMEOUT 30)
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
            --bridge $<TARGET_FILE:grimhook-vpn-client> --source ${CMAKE_CURRENT_SOURCE_DIR}
            --output ${CMAKE_CURRENT_BINARY_DIR}/ui-audit)
        set_tests_properties(qml_runtime_themes PROPERTIES TIMEOUT 65)
        add_test(NAME qml_routing_editor COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_qml_runtime.py --editor-only
            --renderer $<TARGET_FILE:cachyvpn-render> --manager $<TARGET_FILE:cachyvpn-manager-tests>
            --bridge $<TARGET_FILE:grimhook-vpn-client> --source ${CMAKE_CURRENT_SOURCE_DIR}
            --output ${CMAKE_CURRENT_BINARY_DIR}/ui-editor)
        set_tests_properties(qml_routing_editor PROPERTIES TIMEOUT 25)
        add_test(NAME qml_without_backend COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_qml_runtime.py --missing
            --renderer $<TARGET_FILE:cachyvpn-render> --manager $<TARGET_FILE:cachyvpn-manager-tests>
            --bridge $<TARGET_FILE:grimhook-vpn-client> --source ${CMAKE_CURRENT_SOURCE_DIR}
            --output ${CMAKE_CURRENT_BINARY_DIR}/ui-missing)
        set_tests_properties(qml_without_backend PROPERTIES TIMEOUT 20)
        add_test(NAME installer_qml_runner COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_installer_runner.py --source ${CMAKE_CURRENT_SOURCE_DIR}
            --renderer $<TARGET_FILE:cachyvpn-render>)
        set_tests_properties(installer_qml_runner PROPERTIES TIMEOUT 20)
        add_test(NAME plasmoid_installation COMMAND dbus-run-session --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/session-bus.conf -- python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plasmoid_package.py --source ${CMAKE_CURRENT_SOURCE_DIR}
            --renderer $<TARGET_FILE:cachyvpn-render> --manager $<TARGET_FILE:cachyvpn-manager-tests>
            --bridge $<TARGET_FILE:grimhook-vpn-client>)
        set_tests_properties(plasmoid_installation PROPERTIES TIMEOUT 30)
    endif()
endif()

cmake_minimum_required(VERSION 3.20)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SLIVERBAR_VERSION LIMIT_COUNT 1)
if(NOT SLIVERBAR_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION must contain one Semantic Versioning number")
endif()

project(sliverbar VERSION "${SLIVERBAR_VERSION}" LANGUAGES C)

include(GNUInstallDirs)
include(CTest)
set(SLIVERBAR_SYSTEM_CONFIG_DIR "/etc/sliverbar")
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(XCB QUIET IMPORTED_TARGET xcb)
    pkg_check_modules(CAIRO_XCB QUIET IMPORTED_TARGET cairo-xcb)
    pkg_check_modules(PANGOCAIRO QUIET IMPORTED_TARGET pangocairo)
    pkg_check_modules(GIO QUIET IMPORTED_TARGET gio-2.0 gio-unix-2.0)
    pkg_check_modules(EDS QUIET IMPORTED_TARGET libecal-2.0 libedataserver-1.2)
    pkg_check_modules(XKBCOMMON_X11 QUIET IMPORTED_TARGET xkbcommon-x11)
    pkg_check_modules(XCB_RANDR QUIET IMPORTED_TARGET xcb-randr)
endif()

option(SLIVERBAR_SANITIZERS "Enable address and undefined-behavior sanitizers" OFF)
option(SLIVERBAR_WITH_XCB "Build the native XCB event backend when available" ON)
set(SLIVERBAR_EDS "AUTO" CACHE STRING
    "Evolution Data Server support: AUTO, ON, or OFF")
set_property(CACHE SLIVERBAR_EDS PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${SLIVERBAR_EDS}" SLIVERBAR_EDS)
if(NOT SLIVERBAR_EDS MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "SLIVERBAR_EDS must be AUTO, ON, or OFF")
endif()
if(SLIVERBAR_EDS STREQUAL "ON" AND NOT EDS_FOUND)
    message(FATAL_ERROR
        "SLIVERBAR_EDS=ON requires libecal-2.0 and libedataserver-1.2")
endif()

add_library(sliverbar_core
    src/agenda.c
    src/agenda_provider.c
    src/app_launcher.c
    src/config.c
    src/control_ipc.c
    src/inhibitor.c
    src/modules.c
    src/power_actions.c
    src/power_profiles.c
    src/timer.c
    src/util.c
    src/weather_forecast.c
)
target_include_directories(sliverbar_core PUBLIC include)
target_compile_features(sliverbar_core PUBLIC c_std_17)
target_compile_definitions(sliverbar_core PRIVATE _GNU_SOURCE _POSIX_C_SOURCE=200809L)
target_compile_options(sliverbar_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
if(GIO_FOUND)
    target_link_libraries(sliverbar_core PRIVATE PkgConfig::GIO)
    target_compile_definitions(sliverbar_core PRIVATE HAVE_GIO=1)
endif()
if(NOT SLIVERBAR_EDS STREQUAL "OFF" AND EDS_FOUND)
    find_package(Threads REQUIRED)
    target_link_libraries(
        sliverbar_core PRIVATE PkgConfig::EDS Threads::Threads
    )
    target_compile_definitions(sliverbar_core PRIVATE HAVE_EDS=1)
    message(STATUS "Evolution Data Server agenda support enabled")
else()
    message(STATUS "Evolution Data Server agenda support disabled")
endif()

add_executable(sliverbar src/main.c)
target_link_libraries(sliverbar PRIVATE sliverbar_core)
target_compile_definitions(sliverbar PRIVATE _GNU_SOURCE _POSIX_C_SOURCE=200809L)
target_compile_definitions(
    sliverbar PRIVATE
    SLIVERBAR_SYSTEM_CONFIG="${SLIVERBAR_SYSTEM_CONFIG_DIR}/panel.conf"
)
configure_file(include/version.h.in generated/version.h @ONLY)
target_include_directories(sliverbar PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(SLIVERBAR_WITH_XCB AND XCB_FOUND AND CAIRO_XCB_FOUND AND PANGOCAIRO_FOUND)
    target_sources(
        sliverbar PRIVATE
        src/native_panel.c
        src/native_popup.c
        src/native_tray.c
        src/workspace_backend.c
    )
    target_link_libraries(
        sliverbar PRIVATE PkgConfig::XCB PkgConfig::CAIRO_XCB PkgConfig::PANGOCAIRO
    )
    target_compile_definitions(sliverbar PRIVATE HAVE_XCB=1 HAVE_NATIVE_PANEL=1)
    if(XKBCOMMON_X11_FOUND)
        target_link_libraries(sliverbar PRIVATE PkgConfig::XKBCOMMON_X11)
        target_compile_definitions(sliverbar PRIVATE HAVE_XKBCOMMON_X11=1)
    endif()
    if(XCB_RANDR_FOUND)
        target_link_libraries(sliverbar PRIVATE PkgConfig::XCB_RANDR)
        target_compile_definitions(sliverbar PRIVATE HAVE_XCB_RANDR=1)
    endif()
    set(SLIVERBAR_NATIVE_PANEL ON)
else()
    message(STATUS "Native X11 dependencies unavailable or disabled; building CLI-only fallback")
endif()
target_compile_options(sliverbar PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)

if(SLIVERBAR_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(target sliverbar_core sliverbar test_core)
        if(NOT TARGET ${target})
            continue()
        endif()
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

configure_file(config/panel.conf panel.conf COPYONLY)
configure_file(man/sliverbar.1.in sliverbar.1 @ONLY)
file(READ config/panel.conf SLIVERBAR_TEST_CONFIG)
string(REPLACE "monitor=primary" "monitor=RIGHT"
       SLIVERBAR_MULTI_MONITOR_CONFIG "${SLIVERBAR_TEST_CONFIG}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/panel-multi-monitor.conf"
     "${SLIVERBAR_MULTI_MONITOR_CONFIG}")
install(TARGETS sliverbar RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES config/panel.conf DESTINATION ${SLIVERBAR_SYSTEM_CONFIG_DIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/sliverbar.1"
        DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)

set(CPACK_PACKAGE_NAME "sliverbar")
set(CPACK_PACKAGE_VENDOR "Sliverbar contributors")
set(CPACK_PACKAGE_CONTACT "Sliverbar contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Lightweight native X11 panel with EWMH and optional bspwm support")
set(CPACK_PACKAGE_DESCRIPTION
    "Sliverbar is a lightweight native X11 panel with configurable modules, EWMH workspaces, optional bspwm integration, an application launcher, a system tray, and power controls.")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/thomastuul/sliverbar")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_RELOCATABLE OFF)
set(CPACK_SET_DESTDIR ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "x11")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "shared-mime-info")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${CPACK_PACKAGE_HOMEPAGE_URL}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/conffiles"
     "/etc/sliverbar/panel.conf\n")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_CURRENT_BINARY_DIR}/conffiles")
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-only")
set(CPACK_RPM_PACKAGE_GROUP "User Interface/Desktops")
set(CPACK_RPM_PACKAGE_RELOCATABLE OFF)
set(CPACK_RPM_PACKAGE_REQUIRES "shared-mime-info")
include(CPack)

if(BUILD_TESTING)
    add_executable(test_core tests/test_core.c)
    target_link_libraries(test_core PRIVATE sliverbar_core)
    target_compile_definitions(
        test_core PRIVATE
        SLIVERBAR_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_compile_options(test_core PRIVATE -Wall -Wextra -Wpedantic)
    if(GIO_FOUND)
        add_executable(test_app_defaults tests/test_app_defaults.c)
        target_link_libraries(test_app_defaults PRIVATE sliverbar_core)
        target_compile_options(test_app_defaults PRIVATE -Wall -Wextra -Wpedantic)
        if(SLIVERBAR_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_app_defaults PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_app_defaults PRIVATE -fsanitize=address,undefined)
        endif()
        add_test(NAME app_defaults COMMAND test_app_defaults)
        set_tests_properties(app_defaults PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(NOT SLIVERBAR_EDS STREQUAL "OFF" AND EDS_FOUND)
        add_executable(test_agenda_timezone tests/test_agenda_timezone.c)
        target_link_libraries(
            test_agenda_timezone PRIVATE sliverbar_core PkgConfig::EDS
        )
        target_compile_options(
            test_agenda_timezone PRIVATE -Wall -Wextra -Wpedantic
        )
        if(SLIVERBAR_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(
                test_agenda_timezone PRIVATE
                -fsanitize=address,undefined -fno-omit-frame-pointer
            )
            target_link_options(
                test_agenda_timezone PRIVATE -fsanitize=address,undefined
            )
        endif()
        add_test(NAME agenda_timezone COMMAND test_agenda_timezone)
    endif()
    if(SLIVERBAR_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_core PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(test_core PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME core COMMAND test_core)
    add_test(NAME check_config COMMAND sliverbar --config ${CMAKE_CURRENT_BINARY_DIR}/panel.conf --check-config)
    add_test(NAME version COMMAND sliverbar --version)
    add_test(NAME invalid_action COMMAND sliverbar --action volume invalid)
    set_tests_properties(invalid_action PROPERTIES WILL_FAIL TRUE)
    add_test(NAME diagnose COMMAND sliverbar --config ${CMAKE_CURRENT_BINARY_DIR}/panel.conf --diagnose)
    add_test(
        NAME weather_json_only
        COMMAND ${CMAKE_COMMAND}
                -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/src/main.c
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/weather-json-only.cmake
    )
    add_test(
        NAME config_search
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/config-search.sh
                $<TARGET_FILE:sliverbar>
    )
    add_test(
        NAME weather_locations
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/weather-locations.sh
                $<TARGET_FILE:sliverbar>
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/weather-forecast.json
    )
    set_tests_properties(version PROPERTIES
        PASS_REGULAR_EXPRESSION "^sliverbar ${PROJECT_VERSION}"
    )
    if(SLIVERBAR_NATIVE_PANEL)
        add_executable(test_native_popup tests/test_native_popup.c src/native_popup.c)
        target_compile_definitions(test_native_popup PRIVATE
            HAVE_NATIVE_PANEL=1
            SLIVERBAR_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        )
        target_link_libraries(test_native_popup PRIVATE
            sliverbar_core PkgConfig::XCB PkgConfig::CAIRO_XCB PkgConfig::PANGOCAIRO
        )
        target_compile_options(test_native_popup PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
        if(XKBCOMMON_X11_FOUND)
            target_compile_definitions(test_native_popup PRIVATE HAVE_XKBCOMMON_X11=1)
            target_link_libraries(test_native_popup PRIVATE PkgConfig::XKBCOMMON_X11)
        endif()
        add_executable(test_floating tests/test_floating.c src/native_panel.c src/native_tray.c)
        target_compile_definitions(test_floating PRIVATE HAVE_NATIVE_PANEL=1)
        target_link_libraries(test_floating PRIVATE sliverbar_core PkgConfig::XCB PkgConfig::CAIRO_XCB PkgConfig::PANGOCAIRO)
        target_compile_options(test_floating PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
        add_executable(test_native_tray tests/test_native_tray.c src/native_tray.c)
        target_link_libraries(test_native_tray PRIVATE sliverbar_core PkgConfig::XCB)
        target_compile_options(test_native_tray PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
        if(SLIVERBAR_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_native_popup PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_native_popup PRIVATE -fsanitize=address,undefined)
            target_compile_options(test_floating PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_floating PRIVATE -fsanitize=address,undefined)
            target_compile_options(test_native_tray PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_native_tray PRIVATE -fsanitize=address,undefined)
        endif()
        find_program(XVFB_RUN xvfb-run)
        if(XVFB_RUN)
            if(XKBCOMMON_X11_FOUND)
                add_test(NAME native_popup_forecast
                         COMMAND ${XVFB_RUN} -a -s "-screen 0 1800x1400x24"
                                 $<TARGET_FILE:test_native_popup>)
                set_tests_properties(native_popup_forecast PROPERTIES TIMEOUT 30)
            endif()
            find_program(XDOTOOL_EXECUTABLE xdotool)
            if(XDOTOOL_EXECUTABLE AND XKBCOMMON_X11_FOUND)
                add_test(NAME logout_failure_feedback
                         COMMAND ${XVFB_RUN} -a -s "-screen 0 1280x720x24"
                                 sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/xvfb-logout.sh
                                 $<TARGET_FILE:sliverbar>)
                set_tests_properties(logout_failure_feedback PROPERTIES TIMEOUT 20)
            endif()
            add_test(NAME floating_corners_and_compositor
                     COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_floating>)
            add_test(NAME native_tray_visibility
                     COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_native_tray>)
            add_test(NAME native_tray_small_screen
                     COMMAND ${XVFB_RUN} -a -s "-screen 0 800x600x24"
                             $<TARGET_FILE:test_native_tray>)
            add_test(
                NAME native_panel_smoke
                COMMAND ${XVFB_RUN} -a $<TARGET_FILE:sliverbar>
                        --config ${CMAKE_CURRENT_BINARY_DIR}/panel.conf --smoke-test
            )
            add_test(
                NAME native_multi_monitor
                COMMAND ${XVFB_RUN} -a ${CMAKE_CURRENT_SOURCE_DIR}/tests/xvfb-multi-monitor.sh
                        $<TARGET_FILE:sliverbar>
                        ${CMAKE_CURRENT_BINARY_DIR}/panel-multi-monitor.conf
            )
            add_test(
                NAME native_second_xscreen
                COMMAND ${XVFB_RUN} -a -s "-screen 0 800x600x24 -screen 1 1024x768x24"
                        ${CMAKE_CURRENT_SOURCE_DIR}/tests/xvfb-second-screen.sh
                        $<TARGET_FILE:sliverbar>
                        ${CMAKE_CURRENT_BINARY_DIR}/panel.conf
            )
            add_test(
                NAME native_workspace_backends
                COMMAND ${XVFB_RUN} -a
                        ${CMAKE_CURRENT_SOURCE_DIR}/tests/xvfb-workspace-backends.sh
                        $<TARGET_FILE:sliverbar>
                        ${CMAKE_CURRENT_BINARY_DIR}/panel.conf
            )
            add_test(
                NAME native_control_ipc
                COMMAND ${XVFB_RUN} -a
                        ${CMAKE_CURRENT_SOURCE_DIR}/tests/xvfb-control-ipc.sh
                        $<TARGET_FILE:sliverbar>
                        ${CMAKE_CURRENT_BINARY_DIR}/panel.conf
            )
        endif()
    endif()
endif()

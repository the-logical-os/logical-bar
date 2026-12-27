cmake_minimum_required(VERSION 3.20)
project(logical-bar LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CTest)
include(CheckCXXSourceCompiles)

option(LOGICAL_BAR_SANITIZE "Build with Address/UndefinedBehavior sanitizers" OFF)
set(LBAR_SANITIZE_FLAGS "")
if(LOGICAL_BAR_SANITIZE)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
    set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
    check_cxx_source_compiles("int main() { return 0; }" LBAR_HAS_ASAN_UBSAN)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(LBAR_HAS_ASAN_UBSAN)
        set(LBAR_SANITIZE_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer -g)
        message(STATUS "logical-bar: enabling -fsanitize=address,undefined")
    else()
        set(LBAR_SANITIZE_FLAGS -fsanitize=undefined -fsanitize-trap=all -D_GLIBCXX_ASSERTIONS -fno-omit-frame-pointer -g)
        message(STATUS "logical-bar: libasan/libubsan runtime libraries not installed; falling back to inline trapping UBSan (-fsanitize=undefined -fsanitize-trap=all -D_GLIBCXX_ASSERTIONS)")
    endif()
endif()

find_package(PkgConfig REQUIRED)
find_package(nlohmann_json REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)
pkg_check_modules(LIBSYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(LIBRSVG REQUIRED IMPORTED_TARGET librsvg-2.0)
pkg_check_modules(GDK_PIXBUF REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0)
pkg_check_modules(LIBPNG REQUIRED IMPORTED_TARGET libpng)

find_package(logical-ui 1 CONFIG QUIET)
if(NOT TARGET logical-ui::logical-ui)
    pkg_check_modules(LOGICAL_UI REQUIRED IMPORTED_TARGET logical-ui>=1.0)
    add_library(logical-ui::logical-ui ALIAS PkgConfig::LOGICAL_UI)
endif()

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/protocols")
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN_DIR}")

function(add_wayland_protocol XML_NAME)
    set(XML_PATH "${PROTO_DIR}/${XML_NAME}.xml")
    if(NOT EXISTS "${XML_PATH}")
        if(NOT WAYLAND_PROTOCOLS_DIR)
            find_package(PkgConfig REQUIRED)
            pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
        endif()
        file(GLOB _SYS_XML "${WAYLAND_PROTOCOLS_DIR}/*/*/${XML_NAME}.xml")
        if(NOT _SYS_XML)
            message(FATAL_ERROR "Wayland protocol ${XML_NAME}.xml not found in ${PROTO_DIR} or ${WAYLAND_PROTOCOLS_DIR}")
        endif()
        list(GET _SYS_XML 0 XML_PATH)
    endif()
    set(HEADER_OUT "${GEN_DIR}/${XML_NAME}-client-protocol.h")
    set(CODE_OUT "${GEN_DIR}/${XML_NAME}-protocol.c")
    add_custom_command(
        OUTPUT "${HEADER_OUT}" "${CODE_OUT}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${XML_PATH}" "${HEADER_OUT}"
        COMMAND "${WAYLAND_SCANNER}" private-code "${XML_PATH}" "${CODE_OUT}"
        DEPENDS "${XML_PATH}"
        COMMENT "Generating Wayland protocol ${XML_NAME}"
    )
    list(APPEND PROTO_SRCS "${CODE_OUT}")
    list(APPEND PROTO_HDRS "${HEADER_OUT}")
    set(PROTO_SRCS "${PROTO_SRCS}" PARENT_SCOPE)
    set(PROTO_HDRS "${PROTO_HDRS}" PARENT_SCOPE)
endfunction()

add_wayland_protocol(xdg-shell)
add_wayland_protocol(wlr-layer-shell-unstable-v1)
add_wayland_protocol(hyprland-focus-grab-v1)
add_wayland_protocol(cursor-shape-v1)
add_wayland_protocol(tablet-unstable-v2)
add_wayland_protocol(xdg-output-unstable-v1)
add_wayland_protocol(viewporter)
add_wayland_protocol(fractional-scale-v1)

add_subdirectory(libs/logical-pkg)
if(LBAR_SANITIZE_FLAGS)
    target_compile_options(logical_pkg PRIVATE ${LBAR_SANITIZE_FLAGS})
    target_link_options(logical_pkg PUBLIC ${LBAR_SANITIZE_FLAGS})
endif()

add_library(logical_bar_core STATIC
    ${PROTO_SRCS}
    ${PROTO_HDRS}
    src/core/Types.cpp
    src/core/ConfigManager.cpp
    src/core/IpcServer.cpp
    src/wayland/WaylandApp.cpp
    src/ui/BarPrimitives.cpp
    src/ui/TextFieldController.cpp
    src/ui/PackageManagerView.cpp
    src/services/ProcessRunner.cpp
    src/services/SystemInfoService.cpp
    src/services/ResourceUsageService.cpp
    src/services/TodoService.cpp
    src/services/RecordingService.cpp
    src/services/HyprlandService.cpp
    src/services/DesktopEntries.cpp
    src/services/IconTheme.cpp
    src/services/AudioService.cpp
    src/services/AudioSpectrumService.cpp
    src/services/BrightnessService.cpp
    src/services/MprisService.cpp
    src/services/BatteryService.cpp
    src/services/NetworkService.cpp
    src/services/BluetoothService.cpp
    src/services/WeatherService.cpp
    src/services/SysTrayService.cpp
    src/services/NotificationService.cpp
    src/services/TimerService.cpp
    src/services/QuickTileManifest.cpp
    src/services/QuickToggleService.cpp
    src/services/TranslatorService.cpp
    src/bar/BarState.cpp
    src/bar/BarWindow.cpp
    src/bar/BarWindowRender.cpp
    src/bar/BarPopups.cpp
    src/osd/OnScreenDisplay.cpp
    src/media/MediaControls.cpp
    src/session/SessionScreen.cpp
    src/sidebar_right/SidebarRightRender.cpp
    src/sidebar_right/SidebarRight.cpp
    src/sidebar_left/SidebarLeftRender.cpp
    src/sidebar_left/SidebarLeft.cpp
)

target_include_directories(logical_bar_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${GEN_DIR}"
)

target_compile_definitions(logical_bar_core PUBLIC
    LOGICAL_BAR_SOURCE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    LOGICAL_BAR_INSTALLED_ASSETS_DIR="${CMAKE_INSTALL_FULL_DATADIR}/logical-bar/assets/icons"
    LOGICAL_BAR_SYSCONF_DIR="/etc/logical-bar"
    LOGICAL_BAR_DATADIR="${CMAKE_INSTALL_FULL_DATADIR}/logical-bar"
)

target_compile_options(logical_bar_core PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-parameter -O2 ${LBAR_SANITIZE_FLAGS}>
)
if(LBAR_SANITIZE_FLAGS)
    target_link_options(logical_bar_core PUBLIC ${LBAR_SANITIZE_FLAGS})
endif()

target_link_libraries(logical_bar_core PUBLIC
    logical-ui::logical-ui
    logical-pkg::logical-pkg
    PkgConfig::WAYLAND_CLIENT
    PkgConfig::XKBCOMMON
    PkgConfig::LIBSYSTEMD
    PkgConfig::LIBRSVG
    PkgConfig::GDK_PIXBUF
    PkgConfig::LIBPNG
    ${CMAKE_DL_LIBS}
    pthread
)

add_executable(logical-bar
    src/main.cpp
)

target_compile_options(logical-bar PRIVATE
    -Wall -Wextra -Wno-unused-parameter -O2 ${LBAR_SANITIZE_FLAGS}
)

target_link_libraries(logical-bar PRIVATE
    logical_bar_core
)

if(BUILD_TESTING)
    add_executable(logical-bar-tests
        tests/test_screenshots.cpp
    )
    target_compile_definitions(logical-bar-tests PRIVATE
        LOGICAL_BAR_SNAPSHOT_DIR="${CMAKE_CURRENT_BINARY_DIR}/snapshots"
    )
    target_compile_options(logical-bar-tests PRIVATE
        -Wall -Wextra -Wno-unused-parameter -O2 ${LBAR_SANITIZE_FLAGS}
    )
    target_link_libraries(logical-bar-tests PRIVATE
        logical_bar_core
    )
    add_test(NAME logical-bar-tests COMMAND logical-bar-tests)
endif()

install(TARGETS logical-bar
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/logical-bar/assets/icons"
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/data/logical-settings/30-logical-bar.json"
    DESTINATION "/etc/logical-settings.d"
)

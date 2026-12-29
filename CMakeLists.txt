cmake_minimum_required(VERSION 3.20)
project(logical-bar VERSION 3.0.0 LANGUAGES C CXX)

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

option(LOGICAL_USE_INSTALLED_DEPS "Prefer installed logical-* packages over sibling source trees" OFF)
if(NOT TARGET logical-toolkit::core)
    if(NOT LOGICAL_USE_INSTALLED_DEPS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../logical-toolkit/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../logical-toolkit"
                         "${CMAKE_CURRENT_BINARY_DIR}/_deps/logical-toolkit"
                         EXCLUDE_FROM_ALL)
    else()
        find_package(logical-toolkit 3 CONFIG REQUIRED)
    endif()
endif()

set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN_DIR}")

add_wayland_protocol(xdg-shell)
add_wayland_protocol(wlr-layer-shell-unstable-v1)
add_wayland_protocol(hyprland-focus-grab-v1)
add_wayland_protocol(cursor-shape-v1)
add_wayland_protocol(tablet-unstable-v2)
add_wayland_protocol(xdg-output-unstable-v1)
add_wayland_protocol(viewporter)
add_wayland_protocol(fractional-scale-v1)

if(LBAR_SANITIZE_FLAGS AND TARGET logical-toolkit-pkg)
    target_compile_options(logical-toolkit-pkg PRIVATE ${LBAR_SANITIZE_FLAGS})
    target_link_options(logical-toolkit-pkg PUBLIC ${LBAR_SANITIZE_FLAGS})
endif()

add_library(logical_bar_core STATIC
    ${PROTO_SRCS}
    ${PROTO_HDRS}
    src/core/Types.cpp
    src/core/ConfigManager.cpp
    src/wayland/WaylandApp.cpp
    src/ui/BarPrimitives.cpp
    src/ui/PackageManagerView.cpp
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
    src/services/GameModeService.cpp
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
    src/sidebar_right/SidebarRightNotifications.cpp
    src/sidebar_right/SidebarRightBottom.cpp
    src/sidebar_right/SidebarRightDialogs.cpp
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
    logical-toolkit::core
    logical-toolkit::ui
    logical-toolkit::pkg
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

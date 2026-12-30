cmake_minimum_required(VERSION 3.21)
project(kira-rgb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB kira_rgb_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM kira_rgb_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(kira_rgb_core STATIC ${kira_rgb_sources})
target_include_directories(kira_rgb_core PUBLIC src)
target_link_libraries(kira_rgb_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(kira_rgb_core PUBLIC -Wall -Wextra)

add_executable(kira-rgb src/main.cpp src/resources.qrc)
target_link_libraries(kira-rgb PRIVATE kira_rgb_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(kira_rgb_tests tests/kira_rgb_tests.cpp src/resources.qrc)
target_link_libraries(kira_rgb_tests PRIVATE kira_rgb_core Qt6::Test)
add_test(NAME kira_rgb_tests COMMAND kira_rgb_tests)
set_tests_properties(kira_rgb_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
configure_file(share/kira-rgb.service.in ${CMAKE_CURRENT_BINARY_DIR}/kira-rgb.service @ONLY)
install(TARGETS kira-rgb RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/kira-rgb.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/kira-rgb.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kira-rgb)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/kira-rgb.service DESTINATION lib/systemd/user)
install(FILES share/60-kira-rgb.rules DESTINATION lib/udev/rules.d)
install(FILES share/kira-rgb-modules.conf DESTINATION lib/modules-load.d RENAME kira-rgb.conf)
install(DIRECTORY plugin/kira-rgb DESTINATION ${CMAKE_INSTALL_DATADIR}/kira-rgb/plugin)

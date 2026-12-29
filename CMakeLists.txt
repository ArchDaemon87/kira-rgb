cmake_minimum_required(VERSION 3.21)
project(lyra LANGUAGES CXX)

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
file(GLOB lyra_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM lyra_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(lyra_core STATIC ${lyra_sources})
target_include_directories(lyra_core PUBLIC src)
target_link_libraries(lyra_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(lyra_core PUBLIC -Wall -Wextra)

add_executable(lyra src/main.cpp src/resources.qrc)
target_link_libraries(lyra PRIVATE lyra_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(lyra_tests tests/lyra_tests.cpp src/resources.qrc)
target_link_libraries(lyra_tests PRIVATE lyra_core Qt6::Test)
add_test(NAME lyra_tests COMMAND lyra_tests)
set_tests_properties(lyra_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
configure_file(share/lyra.service.in ${CMAKE_CURRENT_BINARY_DIR}/lyra.service @ONLY)
install(TARGETS lyra RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/lyra.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/lyra.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/lyra)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lyra.service DESTINATION lib/systemd/user)
install(FILES share/60-lyra.rules DESTINATION lib/udev/rules.d)
install(FILES share/lyra-modules.conf DESTINATION lib/modules-load.d RENAME lyra.conf)
install(DIRECTORY plugin/lyra DESTINATION ${CMAKE_INSTALL_DATADIR}/lyra/plugin)

cmake_minimum_required(VERSION 3.21)
project(omargb LANGUAGES CXX)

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
file(GLOB omargb_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omargb_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omargb_core STATIC ${omargb_sources})
target_include_directories(omargb_core PUBLIC src)
target_link_libraries(omargb_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(omargb_core PUBLIC -Wall -Wextra)

add_executable(omargb src/main.cpp src/resources.qrc)
target_link_libraries(omargb PRIVATE omargb_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omargb_tests tests/omargb_tests.cpp src/resources.qrc)
target_link_libraries(omargb_tests PRIVATE omargb_core Qt6::Test)
add_test(NAME omargb_tests COMMAND omargb_tests)
set_tests_properties(omargb_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omargb RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omargb.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omargb.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omargb)

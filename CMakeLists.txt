cmake_minimum_required(VERSION 3.21)
project(oma3dprint VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Quick3D DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB oma3dprint_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM oma3dprint_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(oma3dprint_core STATIC ${oma3dprint_sources})
target_include_directories(oma3dprint_core PUBLIC src)
target_link_libraries(oma3dprint_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Quick3D Qt6::DBus)
target_compile_options(oma3dprint_core PUBLIC -Wall -Wextra)

add_executable(oma3dprint src/main.cpp src/resources.qrc)
target_link_libraries(oma3dprint PRIVATE oma3dprint_core)

# The tests load the real Main.qml, so they carry the resources too: one
# program for the slicer side, one for the printer side.
enable_testing()
foreach(suite plate_tests monitor_tests)
  add_executable(${suite} tests/${suite}.cpp src/resources.qrc)
  target_link_libraries(${suite} PRIVATE oma3dprint_core Qt6::Test)
  add_test(NAME ${suite} COMMAND ${suite})
  set_tests_properties(${suite} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;OMA3DPRINT_NO_NOTIFY=1")
endforeach()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS oma3dprint RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/oma3dprint.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/oma3dprint.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/oma3dprint)

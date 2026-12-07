cmake_minimum_required(VERSION 3.21)
project(omacut LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(omacut_qt_components Core Gui Qml Quick QuickControls2 Multimedia Test)
if(NOT WIN32)
  list(APPEND omacut_qt_components DBus)
endif()
find_package(Qt6 REQUIRED COMPONENTS ${omacut_qt_components})

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omacut_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omacut_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
if(WIN32)
  list(REMOVE_ITEM omacut_sources
    ${CMAKE_SOURCE_DIR}/src/portalfilepicker.cpp
    ${CMAKE_SOURCE_DIR}/src/portalfilepicker.h)
else()
  list(REMOVE_ITEM omacut_sources
    ${CMAKE_SOURCE_DIR}/src/winfilepicker.cpp
    ${CMAKE_SOURCE_DIR}/src/winfilepicker.h)
endif()
if(NOT APPLE)
  list(REMOVE_ITEM omacut_sources
    ${CMAKE_SOURCE_DIR}/src/macfilepicker.h)
endif()
add_library(omacut_core STATIC ${omacut_sources})
target_include_directories(omacut_core PUBLIC src)
target_link_libraries(omacut_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia)
if(WIN32)
  target_link_libraries(omacut_core PUBLIC ole32 shell32 uuid)
else()
  target_link_libraries(omacut_core PUBLIC Qt6::DBus)
endif()
target_compile_options(omacut_core PUBLIC -Wall -Wextra)

if(APPLE)
  enable_language(OBJCXX)
  target_sources(omacut_core PRIVATE src/macfilepicker.mm)
  set_source_files_properties(src/macfilepicker.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(omacut_core PUBLIC "-framework AppKit" "-framework UniformTypeIdentifiers")
endif()

add_executable(omacut src/main.cpp src/resources.qrc)
target_link_libraries(omacut PRIVATE omacut_core)
if(WIN32)
  target_sources(omacut PRIVATE pkgbuild/omacut.rc)
  set_target_properties(omacut PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# The tests read the QML they drive straight from src/, beside this file.
enable_testing()
add_executable(omacut_tests tests/omacut_tests.cpp)
target_link_libraries(omacut_tests PRIVATE omacut_core Qt6::Test)
# GCC on aarch64 notes that passing a std::pair changed ABI in GCC 10.1, which
# only matters when linking against objects built by GCC 9 or older.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  target_compile_options(omacut_tests PRIVATE -Wno-psabi)
endif()
add_test(NAME omacut_tests COMMAND omacut_tests)
set_tests_properties(omacut_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

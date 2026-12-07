cmake_minimum_required(VERSION 3.22)

# Statische MSVC-Runtime: das Plugin braucht kein extra VC++-Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Versionsnummer kommt aus der Datei VERSION (wird beim Release hochgezählt)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" APP_VERSION LIMIT_COUNT 1)
string(STRIP "${APP_VERSION}" APP_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

project(PbGate2 VERSION ${APP_VERSION})

add_subdirectory(libs/JUCE)
include(design/DesignSystem.cmake)
include(kit/PbKit.cmake)

pb_add_plugin(PbGate2
    NAME        "FH Gate 2"
    CODE        Gat2
    PRO
    CATEGORIES  Fx Dynamics
    SOURCES     Source/Gate2Dsp.cpp Source/Plugin.cpp
    DSP_SOURCES Source/Gate2Dsp.cpp
    TEST        Tests/Gate2Test.cpp
    STRINGS     Source/Strings.cpp)

design_system_add_test()

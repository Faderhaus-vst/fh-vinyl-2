cmake_minimum_required(VERSION 3.22)

# Statische MSVC-Runtime: das Plugin braucht kein extra VC++-Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Versionsnummer kommt aus der Datei VERSION (wird beim Release hochgezählt)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" APP_VERSION LIMIT_COUNT 1)
string(STRIP "${APP_VERSION}" APP_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

project(PbVinyl2 VERSION ${APP_VERSION})

add_subdirectory(libs/JUCE)
include(design/DesignSystem.cmake)
include(kit/PbKit.cmake)

pb_add_plugin(PbVinyl2
    NAME        "FH Vinyl 2"
    CODE        Vny2
    CATEGORIES  Fx Distortion
    SOURCES     Source/VinylDsp.cpp Source/VinylSkin.cpp Source/ClassicPresetBar.cpp Source/Plugin.cpp
    DSP_SOURCES Source/VinylDsp.cpp
    TEST        Tests/Vinyl2Test.cpp
    STRINGS     Source/Strings.cpp)

design_system_add_test()

# Pult-Optik: Schriften (SIL OFL) und Texturen, gemeinsam mit FH Vinyl / FH Vinyl 2 (Resources/pult)
juce_add_binary_data(PbVinyl2Pult
    HEADER_NAME PultData.h
    NAMESPACE   PultData
    SOURCES     Resources/pult/Archivo-ExtraBold.ttf Resources/pult/ArchivoNarrow-Bold.ttf Resources/pult/ShareTechMono-Regular.ttf
                Resources/pult/lack-sanft.png Resources/pult/brushed.png Resources/pult/grain.png)
set_target_properties(PbVinyl2Pult PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
target_link_libraries(PbVinyl2 PRIVATE PbVinyl2Pult)

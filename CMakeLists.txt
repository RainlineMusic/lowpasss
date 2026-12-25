cmake_minimum_required(VERSION 3.22)
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
endif()
set(ibenji_version 1.0.2)
if(CMAKE_HOST_APPLE)
    set(ibenji_version 1.0.3)
endif()
project(lowpasss VERSION ${ibenji_version} LANGUAGES C CXX)
if(MSVC)
    # Hosts may already have loaded a different version of the shared runtime.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()
add_executable(dsp_test tests/DspTest.cpp)
target_include_directories(dsp_test PRIVATE Source)
add_test(NAME streaming COMMAND dsp_test)
option(DSP_ONLY "Build just the portable DSP tests" OFF)
if(DSP_ONLY)
    return()
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/9.0.7
        URL_HASH SHA256=3c05d36036cd218d4102183e202175a73560b97b083ae3b31a39e02ea012d4d9)
    FetchContent_MakeAvailable(JUCE)
endif()
set(formats VST3)
if(APPLE)
    list(APPEND formats AU)
endif()
juce_add_plugin(lowpasss
    COMPANY_NAME "Rainline Music"
    BUNDLE_ID com.rainlinemusic.lowpasss
    PLUGIN_MANUFACTURER_CODE RlnM
    PLUGIN_CODE LpsS
    PRODUCT_NAME "ibenji sauce"
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    FORMATS ${formats}
    VST3_CATEGORIES Fx Filter
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(lowpasss PRIVATE Source/Processor.cpp Source/Editor.cpp)
target_compile_definitions(lowpasss PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
juce_add_binary_data(LowpasssFonts NAMESPACE LowpasssFonts HEADER_NAME LowpasssFonts.h
    SOURCES Assets/ManropeMedium.ttf Assets/ManropeBold.ttf Assets/ManropeExtraBold.ttf Assets/OFL.txt)
set_target_properties(LowpasssFonts PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(lowpasss PRIVATE LowpasssFonts juce::juce_audio_processors juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(lowpasss PRIVATE Source/MacSpectrum.mm)
    set_source_files_properties(Source/MacSpectrum.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    # JUCE's native CAMetalLayer backend with CoreGraphics rasterisation.
    target_compile_definitions(lowpasss PUBLIC
        JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1 USE_COREGRAPHICS_RENDERING=1)
    target_link_libraries(lowpasss PRIVATE "-framework Metal" "-framework QuartzCore")
else()
    target_link_libraries(lowpasss PRIVATE juce::juce_opengl)
endif()
include(cmake/VstLatency.cmake)
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(vst_test tests/VstTest.cpp)
    target_include_directories(vst_test PRIVATE "${clientDir}/../juce_audio_processors_headless/format_types/VST3_SDK")
    if(CMAKE_DL_LIBS)
        target_link_libraries(vst_test PRIVATE ${CMAKE_DL_LIBS})
    endif()
endif()

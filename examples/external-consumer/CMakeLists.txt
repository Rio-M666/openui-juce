cmake_minimum_required(VERSION 3.22)
project(external_juce_host LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Simulate a third-party host project that ALREADY provides JUCE 8.0.6 before
# adding openui-juce via add_subdirectory(). openui-juce MUST respect the host's
# existing juce::juce_core / juce::juce_gui_basics targets instead of fetching JUCE twice.
set(JUCE_MODULES_ONLY ON CACHE BOOL "" FORCE)
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(
    JUCE
    URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.6
)
FetchContent_MakeAvailable(JUCE)

set(OPENUI_JUCE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(OPENUI_JUCE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/openui-juce-sub")

add_executable(external_host_app main.cpp)
target_link_libraries(external_host_app PRIVATE openui::juce)

cmake_minimum_required(VERSION 3.22)
project(openui_juce VERSION 0.1.0 LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OPENUI_JUCE_BUILD_TESTS "Build openui-juce unit and integration tests" ON)
option(OPENUI_JUCE_BUILD_EXAMPLES "Build openui-juce example applications" ON)
option(OPENUI_JUCE_BUILD_GUI "Build JUCE GUI renderer target (openui_juce)" ON)
set(OPENUI_JUCE_PREBUILT_BRIDGE "" CACHE FILEPATH "Optional path to a prebuilt libopenui_juce_bridge static library")
set(OPENUI_JUCE_CARGO_JOBS "2" CACHE STRING "Parallel jobs passed to cargo build")

if(NOT TARGET juce::juce_core)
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
endif()

# Rust C ABI bridge (openui-lang 0.1.1)
set(OPENUI_BRIDGE_CRATE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/rust/openui_juce_bridge")
if(OPENUI_JUCE_PREBUILT_BRIDGE AND EXISTS "${OPENUI_JUCE_PREBUILT_BRIDGE}")
    set(OPENUI_BRIDGE_LIB "${OPENUI_JUCE_PREBUILT_BRIDGE}")
    add_custom_target(openui_juce_bridge_build)
else()
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        set(OPENUI_CARGO_PROFILE_ARGS "--release")
        set(OPENUI_CARGO_PROFILE_DIR "release")
    else()
        set(OPENUI_CARGO_PROFILE_ARGS "")
        set(OPENUI_CARGO_PROFILE_DIR "debug")
    endif()
    set(OPENUI_BRIDGE_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
    set(OPENUI_BRIDGE_LIB "${OPENUI_BRIDGE_TARGET_DIR}/${OPENUI_CARGO_PROFILE_DIR}/libopenui_juce_bridge.a")
    add_custom_target(openui_juce_bridge_build ALL
        COMMAND ${CMAKE_COMMAND} -E env "CARGO_TARGET_DIR=${OPENUI_BRIDGE_TARGET_DIR}"
            cargo build --locked -j ${OPENUI_JUCE_CARGO_JOBS} ${OPENUI_CARGO_PROFILE_ARGS}
        WORKING_DIRECTORY "${OPENUI_BRIDGE_CRATE_DIR}"
        BYPRODUCTS "${OPENUI_BRIDGE_LIB}"
        COMMENT "Building Rust openui_juce_bridge static library"
    )
endif()

add_library(openui_juce_bridge STATIC IMPORTED GLOBAL)
set_target_properties(openui_juce_bridge PROPERTIES IMPORTED_LOCATION "${OPENUI_BRIDGE_LIB}")
add_dependencies(openui_juce_bridge openui_juce_bridge_build)

# Headless C++17 core (Session, Snapshot, Reconciler, StreamController, LlmStreamClient)
add_library(openui_juce_core STATIC
    src/core/snapshot.cpp
    src/core/session.cpp
    src/core/reconciler.cpp
    src/core/stream_controller.cpp
    src/core/llm_stream_client.cpp
)
add_library(openui::juce_core ALIAS openui_juce_core)

set(OPENUI_JUCE_CURL_DEF 0)
if(UNIX AND NOT APPLE)
    find_package(CURL QUIET)
    if(CURL_FOUND)
        set(OPENUI_JUCE_CURL_DEF 1)
    endif()
endif()

target_include_directories(openui_juce_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)
target_compile_definitions(openui_juce_core
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=${OPENUI_JUCE_CURL_DEF}
        JUCE_JACK=0
)
target_link_libraries(openui_juce_core
    PUBLIC
        juce::juce_core
    PRIVATE
        openui_juce_bridge
)
if(OPENUI_JUCE_CURL_DEF)
    target_link_libraries(openui_juce_core PUBLIC CURL::libcurl)
endif()
if(APPLE)
    target_link_libraries(openui_juce_core PUBLIC "-framework Security" "-framework SystemConfiguration")
elseif(UNIX)
    target_link_libraries(openui_juce_core PUBLIC dl pthread m)
endif()

# JUCE GUI renderer target (enabled once src/juce sources are present)
if(OPENUI_JUCE_BUILD_GUI AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/juce/renderer_component.cpp")
    add_library(openui_juce STATIC
        src/juce/component_registry.cpp
        src/juce/builtins.cpp
        src/juce/renderer_component.cpp
    )
    if(APPLE)
        target_sources(openui_juce PRIVATE src/juce/platform_mac.mm)
    endif()
    add_library(openui::juce ALIAS openui_juce)
    target_include_directories(openui_juce
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(openui_juce
        PUBLIC
            openui_juce_core
            juce::juce_gui_basics
    )
endif()

if(OPENUI_JUCE_BUILD_TESTS)
    enable_testing()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/core_tests.cpp")
        add_executable(openui_juce_core_tests tests/core_tests.cpp)
        target_link_libraries(openui_juce_core_tests PRIVATE openui::juce_core)
        target_compile_definitions(openui_juce_core_tests PRIVATE
            OPENUI_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/openui-1.0"
        )
        add_test(NAME openui_juce_core_tests COMMAND openui_juce_core_tests)
    endif()
    if(TARGET openui_juce AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_tests.cpp")
        add_executable(openui_juce_gui_tests tests/gui_tests.cpp)
        target_link_libraries(openui_juce_gui_tests PRIVATE openui::juce)
        add_test(NAME openui_juce_gui_tests COMMAND openui_juce_gui_tests)
    endif()
    if(TARGET openui_juce AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmark.cpp")
        add_executable(openui_juce_benchmark tests/benchmark.cpp)
        target_link_libraries(openui_juce_benchmark PRIVATE openui::juce)
    endif()
endif()

if(OPENUI_JUCE_BUILD_EXAMPLES AND TARGET openui_juce)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/minimal/main.cpp")
        add_executable(openui_minimal examples/minimal/main.cpp)
        target_link_libraries(openui_minimal PRIVATE openui::juce)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/kitchen-sink/main.cpp")
        add_executable(openui_kitchen_sink examples/kitchen-sink/main.cpp)
        target_link_libraries(openui_kitchen_sink PRIVATE openui::juce)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/morph/main.cpp")
        add_executable(openui_morph examples/morph/main.cpp)
        target_link_libraries(openui_morph PRIVATE openui::juce juce::juce_audio_devices)
    endif()
endif()

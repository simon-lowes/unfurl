cmake_minimum_required(VERSION 3.25)

# Both must be set before project(): it creates the deployment target's cache entry,
# and a later set(... CACHE) leaves that entry alone.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
# The Visual C++ runtime linked in, so the plug-ins load on PCs without the redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "MSVC runtime")

project(Unfurl VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(UNFURL_BUILD_TESTS "Build the unit tests" ON)
option(UNFURL_BUILD_CLAP "Build the CLAP format" ON)

# Sanitizer builds for finding bugs, e.g. -DUNFURL_SANITIZE=thread or address,undefined
# (GCC and Clang), or realtime (Clang 20 and later), which checks the functions marked
# UNFURL_NONBLOCKING as they run (see Realtime.h).
set(UNFURL_SANITIZE "" CACHE STRING "Sanitizers to build with, as -fsanitize takes them")
if(UNFURL_SANITIZE)
    add_compile_options(-fsanitize=${UNFURL_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${UNFURL_SANITIZE})

    if(UNFURL_SANITIZE MATCHES "realtime")
        add_compile_options(-Wno-function-effects)
    endif()
endif()

# Debug builds report JUCE's assertions through juce::Logger, so the plugin tests can
# fail on one they didn't expect (tests/plugin/Main.cpp).
add_compile_definitions($<$<CONFIG:Debug>:JUCE_LOG_ASSERTIONS=1>)

include(cmake/Dependencies.cmake)

if(UNFURL_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(source/engine)
add_subdirectory(source/plugin)
add_subdirectory(tools/compare)
add_subdirectory(tools/measure)

if(UNFURL_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# The DSP engine. Plain C++20 with no JUCE dependency, so it can be unit tested,
# benchmarked and reused outside the plugin. Real-time safe: everything is allocated in
# prepare() or a constructor, never while processing.

add_library(unfurl_engine STATIC
    src/BandLayout.cpp
    src/Fft.cpp
    src/LevelFollower.cpp
    src/SpectralAnalyser.cpp)

target_include_directories(unfurl_engine PUBLIC include)

target_compile_features(unfurl_engine PUBLIC cxx_std_20)

target_link_libraries(unfurl_engine PRIVATE unfurl_pffft)

set_target_properties(unfurl_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(unfurl_engine PRIVATE /W4 /permissive-)
else()
    target_compile_options(unfurl_engine PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

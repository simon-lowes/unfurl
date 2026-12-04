# The DSP engine. Plain C++20 with no JUCE dependency, so it can be unit tested,
# benchmarked and reused outside the plugin. Real-time safe: everything is allocated in
# prepare() or a constructor, never while processing.

# The base target curve is data (targets/*.target), compiled in as text so it can be tuned
# without touching code.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/targets/default.target" UNFURL_DEFAULT_TARGET)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/targets/default.target")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/DefaultTarget.cpp" CONTENT
"// Generated from source/engine/targets/default.target; edit that file instead.
namespace unfurl::targets { extern const char* const defaultTarget; const char* const defaultTarget = R\"unfurltarget(@UNFURL_DEFAULT_TARGET@)unfurltarget\"; }
" @ONLY)

add_library(unfurl_engine STATIC
    src/AdaptiveCore.cpp
    src/BandLayout.cpp
    src/Colour.cpp
    src/Fft.cpp
    src/FilterBank.cpp
    src/GainComputer.cpp
    src/LevelFollower.cpp
    src/LongTermMatch.cpp
    src/LowLatencyProcessor.cpp
    src/Oversampler.cpp
    src/SpectralAnalyser.cpp
    src/SpectralProcessor.cpp
    src/Squash.cpp
    src/TargetCurve.cpp
    src/ToneShaper.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/generated/DefaultTarget.cpp")

target_include_directories(unfurl_engine PUBLIC include)

target_compile_features(unfurl_engine PUBLIC cxx_std_20)

target_link_libraries(unfurl_engine PRIVATE unfurl_pffft)

set_target_properties(unfurl_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(unfurl_engine PRIVATE /W4 /permissive-)
else()
    target_compile_options(unfurl_engine PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

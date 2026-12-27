# The DSP engine. Plain C++20 with no JUCE dependency, so it can be unit tested,
# benchmarked and reused outside the plugin. Real-time safe: everything is allocated in
# prepare() or a constructor, never while processing.

# The base target curves are data (targets/*.target), compiled in as text so they can be
# tuned without touching code: default.target is the Universal target, the others are the
# per-source profiles (TargetProfile).
set(UNFURL_TARGET_SOURCES "// Generated from source/engine/targets/*.target; edit those files instead.\nnamespace unfurl::targets\n{\n")
foreach(target_name default vocal bass drums mix)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/targets/${target_name}.target" UNFURL_TARGET_TEXT)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/targets/${target_name}.target")
    string(APPEND UNFURL_TARGET_SOURCES "    extern const char* const ${target_name}Target;\n    const char* const ${target_name}Target = R\"unfurltarget(${UNFURL_TARGET_TEXT})unfurltarget\";\n")
endforeach()
string(APPEND UNFURL_TARGET_SOURCES "}\n")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/DefaultTarget.cpp" CONTENT "${UNFURL_TARGET_SOURCES}" @ONLY)

add_library(unfurl_engine STATIC
    src/AdaptiveCore.cpp
    src/BandFit.cpp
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
    src/TargetCapture.cpp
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

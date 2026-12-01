add_executable(unfurl_tests
    AllocationCounter.cpp
    AnalysisTests.cpp
    ColourTests.cpp
    FftTests.cpp
    GainComputerTests.cpp
    LowLatencyTests.cpp
    OversamplerTests.cpp
    ProgrammeTests.cpp
    SpectralProcessorTests.cpp
    SquashTests.cpp
    TargetTests.cpp
    TripleBufferTests.cpp)

target_link_libraries(unfurl_tests PRIVATE unfurl_engine Catch2::Catch2WithMain)

include(CTest)
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(unfurl_tests ADD_TAGS_AS_LABELS)

add_subdirectory(plugin)

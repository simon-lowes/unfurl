add_executable(unfurl_tests
    AllocationCounter.cpp
    AnalysisTests.cpp
    BandFitTests.cpp
    CaptureTests.cpp
    CleanTests.cpp
    ColourTests.cpp
    CompareTests.cpp
    FftTests.cpp
    GainComputerTests.cpp
    LongTermMatchTests.cpp
    GoldenTests.cpp
    LookAheadTests.cpp
    LowLatencyTests.cpp
    MeasureTests.cpp
    OversamplerTests.cpp
    PhaseTests.cpp
    ProgrammeTests.cpp
    SidechainTests.cpp
    SpectralProcessorTests.cpp
    SquashTests.cpp
    StabilityTests.cpp
    StereoFocusTests.cpp
    TargetTests.cpp
    TripleBufferTests.cpp)

target_link_libraries(unfurl_tests PRIVATE unfurl_engine unfurl_compare_core unfurl_measure_core Catch2::Catch2WithMain)
target_compile_definitions(unfurl_tests PRIVATE UNFURL_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")

include(CTest)
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(unfurl_tests ADD_TAGS_AS_LABELS)

add_subdirectory(plugin)

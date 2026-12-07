# The measurement harness behind docs/SCORECARD.md (README.md here). JUCE-free: it drives
# the engine directly, on synthetic material shared with the tests and a few real recordings
# (corpus/README.md).

add_library(unfurl_measure_core STATIC MeasureCore.cpp)
target_include_directories(unfurl_measure_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(unfurl_measure_core PUBLIC unfurl_engine PRIVATE unfurl_compare_core)
target_compile_definitions(unfurl_measure_core PRIVATE UNFURL_REAL_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus")

add_executable(unfurl_measure main.cpp)
target_link_libraries(unfurl_measure PRIVATE unfurl_measure_core)

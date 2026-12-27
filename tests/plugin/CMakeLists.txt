# Tests that load the whole plugin: state, parameters and processing as a host drives them.
add_executable(unfurl_plugin_tests
    Main.cpp
    EditorTests.cpp
    PluginTests.cpp
    ReferenceFileTests.cpp
    StateTests.cpp
    StressTests.cpp)

target_link_libraries(unfurl_plugin_tests PRIVATE Unfurl Catch2::Catch2)
target_include_directories(unfurl_plugin_tests PRIVATE
    $<TARGET_PROPERTY:Unfurl,INCLUDE_DIRECTORIES>
    ${PROJECT_SOURCE_DIR}/source/plugin
    ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(unfurl_plugin_tests PRIVATE
    $<TARGET_PROPERTY:Unfurl,COMPILE_DEFINITIONS>
    UNFURL_SESSIONS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/sessions"
    UNFURL_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tools/measure/corpus")

# A hang fails in two minutes, not CTest's 25.
catch_discover_tests(unfurl_plugin_tests ADD_TAGS_AS_LABELS PROPERTIES TIMEOUT 120)

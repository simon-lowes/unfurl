# The comparison kit (README.md here): measurement maths free of JUCE and tested with the
# engine, and a command-line tool that renders through the whole plugin.

add_library(unfurl_compare_core STATIC CompareCore.cpp)
target_include_directories(unfurl_compare_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(unfurl_compare_core PUBLIC unfurl_engine)

add_executable(unfurl_compare main.cpp)
target_link_libraries(unfurl_compare PRIVATE unfurl_compare_core Unfurl)
target_include_directories(unfurl_compare PRIVATE
    $<TARGET_PROPERTY:Unfurl,INCLUDE_DIRECTORIES>
    ${PROJECT_SOURCE_DIR}/source/plugin)
target_compile_definitions(unfurl_compare PRIVATE $<TARGET_PROPERTY:Unfurl,COMPILE_DEFINITIONS>)

if(UNFURL_BUILD_TESTS)
    add_test(NAME "Comparison kit renders and compares end to end" COMMAND unfurl_compare selftest)
endif()
